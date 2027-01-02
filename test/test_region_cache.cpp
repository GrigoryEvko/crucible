// The region cache, alone and behind a Vigil that switches between two
// cached variants of one op stream.
//
// The test is several source files that compile as one unit.  This file
// includes each other file by name, so the unit compiles the Vigil one time.
// Each file also parses alone (crucible_test of test/CMakeLists.txt):
//
//   region_cache.h                the shared part
//   this file                     the helpers, the tests of the cache
//                                 alone and main
//   ..._switch.cpp                a switch between two cached variants,
//                                 a lookup that misses, and a region
//                                 whose pool the host refuses
//   ..._migration.cpp             the data that crosses a switch
//   ..._repeated.cpp              switches back and forth

#include "region_cache.h"

#include <crucible/Vigil.h>
#include <foundation/effects/Effect.h>
#include "foundation/limited_child.h"
#include "vigil_harness.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <bit>
#include <cstdint>
#include <cstdio>

using namespace crucible;

namespace test_region_cache {

void* fake_ptr(uint32_t variant, uint32_t iter, uint32_t op) {
    return std::bit_cast<void*>(
        static_cast<std::uintptr_t>((variant + 1) * 0x10000000ULL + (iter + 1) * 0x100000 + (op + 1) * 0x1000));
}

namespace {

// Variant 0 is A, variant 1 is B, and kWideVariant and kNoPlanVariant are the
// wide forms of B.
int64_t tensor_size(uint32_t variant, uint32_t op_idx) {
    if (variant == 0 || op_idx < 3) return 1024;
    if (variant == kNoPlanVariant) return kNoPlanElements;
    return (variant == kWideVariant) ? kWideElements : 2048;
}

}  // namespace

TensorMeta make_meta(void* data_ptr, int64_t size) {
    TensorMeta m{};
    m.set_shape(::crucible::vector_tensor_shape(::crucible::tensor_dim(size)));
    m.dtype = ScalarType::Float;
    m.device_type = DeviceType::CPU;
    m.device_idx = 0;
    m.layout = Layout::Strided;
    m.data_ptr = external_data_ptr(data_ptr);
    return m;
}

OpData make_op(const ShapeHash* shapes, uint32_t variant, uint32_t iter, uint32_t op_idx) {
    OpData d;
    d.entry.schema_hash = SCHEMA[op_idx];
    d.entry.shape_hash = shapes[op_idx];
    d.entry.num_inputs = (op_idx == 0) ? 0 : 1;
    d.entry.num_outputs = 1;

    uint16_t idx = 0;
    if (op_idx > 0) {
        int64_t in_sz = tensor_size(variant, op_idx - 1);
        d.metas.set(::fixy::Index<2>::check(idx++).expect("a test reads an element at or past the count of its array"),
                    make_meta(fake_ptr(variant, iter, op_idx - 1), in_sz));
    }
    int64_t out_sz = tensor_size(variant, op_idx);
    d.metas.set(::fixy::Index<2>::check(idx++).expect("a test reads an element at or past the count of its array"),
                make_meta(fake_ptr(variant, iter, op_idx), out_sz));
    d.n_metas = static_cast<uint16_t>(d.entry.num_inputs + d.entry.num_outputs);
    return d;
}

void feed_record(Vigil& vigil, const ShapeHash* shapes, uint32_t variant, uint32_t iter) {
    for (uint32_t i = 0; i < NUM_OPS; i++) {
        auto d = make_op(shapes, variant, iter, i);
        (void)crucible::test::record_synthetic(vigil, d.entry, d.metas, d.n_metas);
    }
}

void feed_trigger(Vigil& vigil, const ShapeHash* shapes, uint32_t variant, uint32_t iter) {
    for (uint32_t i = 0; i < IterationDetector::K; i++) {
        auto d = make_op(shapes, variant, iter, i);
        (void)crucible::test::record_synthetic(vigil, d.entry, d.metas, d.n_metas);
    }
}

void align_and_activate(Vigil& vigil, const ShapeHash* shapes, uint32_t variant, uint32_t iter) {
    for (uint32_t i = 0; i < K; i++) {
        auto d = make_op(shapes, variant, iter, i);
        auto r = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, r.is_record() && "alignment ops should return RECORD");
    }
    CRUCIBLE_TEST_ASSERT(kTest,
                         vigil.context().is_compiled() && "CrucibleContext should be compiled after K alignment ops");

    for (uint32_t i = K; i < NUM_OPS; i++) {
        auto d = make_op(shapes, variant, iter, i);
        auto r = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, r.is_compiled());
    }
}

namespace {

// A region of no ops with the content hash, which a frame on the arena builds.
[[nodiscard]] DagRef<RegionNode> make_hashed_region(::foundation::effects::Alloc alloc,
                                                    ::fixy::BumpArena<DagArena>& arena, ContentHash hash) {
    return ::foundation::core::with_arena_frame(arena, [alloc, hash](auto& frame) noexcept {
        auto no_ops = frame.template build_array<TraceEntry>(alloc, ::fixy::ElementCount{0},
                                                             [](::fixy::RunStart) noexcept { return TraceEntry{}; });
        const auto region = make_region(alloc, frame, no_ops);
        region->content_hash = hash;
        return region.weaken();
    });
}

// The origin of a test region in the region store: the word of the slot index
// with the first live generation.
[[nodiscard]] HeldRegions::Origin origin_at(uint32_t index) noexcept {
    return HeldRegions::Origin{BackgroundThread::RegionWord{(uint64_t{1} << 32) | index}};
}

// True when the entry of the slot holds region.  The cache reads the region in
// the body that lends it.
[[nodiscard]] bool entry_holds(RegionCache const& cache, HeldRegions const& held,
                               ::fixy::Option<RegionCache::Slot> slot, DagRef<RegionNode const> region) noexcept {
    return slot.match(
        [&cache, &held, region](RegionCache::Slot found) noexcept {
            return cache
                .with_region(held, found,
                             [region](RegionNode const& entry) noexcept {
                                 return ::fixy::same_target(::fixy::some(::fixy::to(entry)), ::fixy::some(region));
                             })
                .value_or(false);
        },
        [] noexcept { return false; });
}

void test_cache_dedup_and_cap() {
    auto test = ::foundation::effects::testing::test();
    HeldRegions held{test.alloc};
    RegionCache cache;

    CRUCIBLE_TEST_ASSERT(kTest, cache.size() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, cache.empty());

    ::fixy::BumpArena<DagArena> arena =
        ::fixy::mint_bump_arena<DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{4096});
    const DagRef<RegionNode> region = make_hashed_region(test.alloc, arena, ContentHash{0x1234});

    cache.insert(held, origin_at(0), region);
    CRUCIBLE_TEST_ASSERT(kTest, cache.size() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, held.lease_count() == 1);

    // One content hash occupies one slot however often it is inserted, and
    // takes no second lease.
    cache.insert(held, origin_at(0), region);
    CRUCIBLE_TEST_ASSERT(kTest, cache.size() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, held.lease_count() == 1);

    for (uint32_t i = 1; i < RegionCache::CAP; i++) {
        const DagRef<RegionNode> r = make_hashed_region(test.alloc, arena, ContentHash{0x1234 + i});
        cache.insert(held, origin_at(i), r);
    }
    CRUCIBLE_TEST_ASSERT(kTest, cache.size() == RegionCache::CAP);

    // Insertion past the capacity evicts the oldest entry instead of
    // growing, and the oldest entry ends its lease.
    const DagRef<RegionNode> overflow = make_hashed_region(test.alloc, arena, ContentHash{0xFFFF});
    cache.insert(held, origin_at(RegionCache::CAP), overflow);
    CRUCIBLE_TEST_ASSERT(kTest, cache.size() == RegionCache::CAP);
    CRUCIBLE_TEST_ASSERT(kTest, held.lease_count() == RegionCache::CAP);

    CRUCIBLE_TEST_ASSERT(kTest, entry_holds(cache, held, cache.find(ContentHash{0xFFFF}), overflow));

    // 0x1234 went in first, so it is the one that leaves.
    CRUCIBLE_TEST_ASSERT(kTest, cache.find(ContentHash{0x1234}).is_none());

    ::fixy::check::pass(kTest, "  test_cache_dedup_and_cap: PASSED\n");
}

// A dropped entry ends its lease, and no door finds it again.  Its place stays empty
// until the ring comes to it, and a region of its hash can come back.
void test_drop_ends_the_entry() {
    auto test = ::foundation::effects::testing::test();
    HeldRegions held{test.alloc};
    RegionCache cache;
    ::fixy::BumpArena<DagArena> arena =
        ::fixy::mint_bump_arena<DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{4096});
    const DagRef<RegionNode> region = make_hashed_region(test.alloc, arena, ContentHash{1});
    const DagRef<RegionNode> beside = make_hashed_region(test.alloc, arena, ContentHash{2});
    cache.insert(held, origin_at(1), region);
    cache.insert(held, origin_at(2), beside);

    cache.drop(held, ContentHash{3});
    CRUCIBLE_TEST_ASSERT(kTest, held.lease_count() == 2);
    cache.drop(held, ContentHash{1});
    cache.drop(held, ContentHash{1});
    CRUCIBLE_TEST_ASSERT(kTest, held.lease_count() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, cache.find(ContentHash{1}).is_none() && cache.find(ContentHash{}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, entry_holds(cache, held, cache.find(ContentHash{2}), beside));

    cache.insert(held, origin_at(1), region);
    CRUCIBLE_TEST_ASSERT(kTest, held.lease_count() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, entry_holds(cache, held, cache.find(ContentHash{1}), region));
    ::fixy::check::pass(kTest, "  test_drop_ends_the_entry: PASSED\n");
}

// insert_beside drops the oldest entry that nobody waits for, and adds nothing
// when each entry is waited for.
void test_insert_beside_keeps_the_waited_entries() {
    auto test = ::foundation::effects::testing::test();
    HeldRegions held{test.alloc};
    RegionCache cache;
    HeldRegions::Holder source{};
    ::fixy::BumpArena<DagArena> arena =
        ::fixy::mint_bump_arena<DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{8192});
    const auto insert_hash = [&](uint32_t hash, ::fixy::View<const ContentHash> waited) {
        held.hold_new(source, origin_at(hash), make_hashed_region(test.alloc, arena, ContentHash{hash}));
        const bool is_kept = cache.insert_beside(held, source, waited);
        held.drop(source);
        return is_kept;
    };
    ::fixy::FixedArray<ContentHash, RegionCache::CAP> waited{};
    for (const RegionCache::Slot slot : ::fixy::IndexRange<RegionCache::CAP>{}) {
        const uint32_t hash = 1 + ::fixy::narrow<uint32_t>(slot.raw()).expect("a slot of the cache");
        waited.set(slot, ContentHash{hash});
        CRUCIBLE_TEST_ASSERT(kTest, insert_hash(hash, waited.view()));
    }

    // Each entry is waited for, so a new region does not enter and an old one
    // takes no second place.
    CRUCIBLE_TEST_ASSERT(kTest, !insert_hash(100, waited.view()) && insert_hash(3, waited.view()));
    CRUCIBLE_TEST_ASSERT(kTest, cache.find(ContentHash{100}).is_none() && cache.size() == RegionCache::CAP);
    CRUCIBLE_TEST_ASSERT(kTest, held.lease_count() == RegionCache::CAP);

    // The entries 4 and 6 are free, and the older one goes first.
    waited.set(::fixy::index<3>(), ContentHash{});
    waited.set(::fixy::index<5>(), ContentHash{});
    CRUCIBLE_TEST_ASSERT(kTest, insert_hash(100, waited.view()));
    CRUCIBLE_TEST_ASSERT(kTest, cache.find(ContentHash{4}).is_none() && cache.find(ContentHash{6}).is_some());
    waited.set(::fixy::index<3>(), ContentHash{100});
    CRUCIBLE_TEST_ASSERT(kTest, insert_hash(101, waited.view()));
    CRUCIBLE_TEST_ASSERT(kTest, cache.find(ContentHash{6}).is_none() && cache.find(ContentHash{100}).is_some());
    CRUCIBLE_TEST_ASSERT(kTest, cache.find(ContentHash{1}).is_some() && held.lease_count() == RegionCache::CAP);

    // With no waited entry the oldest one leaves, as in insert.
    CRUCIBLE_TEST_ASSERT(kTest, insert_hash(102, {}));
    CRUCIBLE_TEST_ASSERT(kTest, cache.find(ContentHash{1}).is_none() && cache.find(ContentHash{2}).is_some());

    ::fixy::check::pass(kTest, "  test_insert_beside_keeps_the_waited_entries: PASSED\n");
}

// find_alternate reads the plan off the region, not off a snapshot taken
// when the region was inserted.
//
// The distinction used to be invisible because the two agreed for every
// region that never changed, and it decided everything for a region whose
// plan arrived after it was cached: insert stored a zero op count for such a
// region, the position bound rejected the zero, and the entry was unfindable
// for the rest of its life in the cache. The one path that could repair it,
// notify_plan_ready, had no caller anywhere in the tree.
//
// Every production insert happens to go through CrucibleContext::activate,
// which refuses a planless region, so the poisoned state was unreachable
// from the runtime and the repair path had nothing to repair. That is an
// argument for deleting the repair path, not for keeping a cache whose
// entries can be silently unfindable: insert is public and takes any region.
void test_find_alternate_tracks_live_plan() {
    auto test = ::foundation::effects::testing::test();
    HeldRegions held{test.alloc};
    RegionCache cache;
    ::fixy::BumpArena<DagArena> arena =
        ::fixy::mint_bump_arena<DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 14});

    // One frame on the arena builds the region and, after the insert, its
    // plan.
    ::foundation::core::with_arena_frame(arena, [alloc = test.alloc, &cache, &held](auto& frame) noexcept {
        auto ops_run = crucible::make_op_run(alloc, frame, 2);
        // A plain View of an arena run: the View carries no brand of its arena.
        ::fixy::View<TraceEntry, 2> const ops = ops_run.view().template window<2>(0).expect("the run holds two ops");
        TraceEntry& op0 = ops.at(::foundation::core::index<0>());
        TraceEntry& op1 = ops.at(::foundation::core::index<1>());
        op0.schema_hash = SchemaHash{0x900};
        op0.shape_hash = ShapeHash{0x901};
        op1.schema_hash = SchemaHash{0x902};
        op1.shape_hash = ShapeHash{0x903};

        const auto made = make_region(alloc, frame, ops_run);
        const DagRef<RegionNode> region = made.weaken();
        CRUCIBLE_TEST_ASSERT(kTest, region->plan.is_none());

        cache.insert(held, origin_at(0), region);
        CRUCIBLE_TEST_ASSERT(kTest, cache.size() == 1);
        CRUCIBLE_TEST_ASSERT(kTest, entry_holds(cache, held, cache.find(region->content_hash), region)
                                        && "a planless region is still cached and still findable by hash");

        // Not eligible to switch to: without a plan the context cannot enter
        // compiled mode, so offering it would strand the caller.
        CRUCIBLE_TEST_ASSERT(kTest, cache.find_alternate(held, 0, op0.schema_hash, op0.shape_hash).is_none());
        CRUCIBLE_TEST_ASSERT(kTest, cache.find_alternate(held, 1, op1.schema_hash, op1.shape_hash).is_none());

        // The plan arrives after the insert. No second call into the cache.
        auto slots_run = frame.array(alloc, std::size_t{1}, TensorSlot{});
        // A plain View of an arena run: the View carries no brand of its arena.
        ::fixy::View<TensorSlot, 1> const slots =
            slots_run.view().template window<1>(0).expect("the run holds one slot");
        TensorSlot& slot = slots.at(::foundation::core::index<0>());
        slot.nbytes = 4096;
        slot.birth_op = OpIndex{0};
        slot.death_op = OpIndex{1};
        slot.slot_id = SlotId{0};
        const auto plan = frame.template make<MemoryPlan>(alloc);
        frame.store(plan, &MemoryPlan::slots, slots_run);
        plan->pool_bytes = 4096;
        frame.store(made, &RegionNode::plan, plan);

        CRUCIBLE_TEST_ASSERT(
            kTest, entry_holds(cache, held, cache.find_alternate(held, 0, op0.schema_hash, op0.shape_hash), region)
                       && "a region cached before its plan existed stayed unfindable after the plan "
                          "arrived: find_alternate is reading an insert-time snapshot again, and the "
                          "repair path for it has no caller");
        CRUCIBLE_TEST_ASSERT(
            kTest, entry_holds(cache, held, cache.find_alternate(held, 1, op1.schema_hash, op1.shape_hash), region));

        // The position bound now means one thing: how many ops the region has.
        CRUCIBLE_TEST_ASSERT(kTest, cache.find_alternate(held, 2, op1.schema_hash, op1.shape_hash).is_none());
        // A matching position with the wrong shape is still a miss.
        CRUCIBLE_TEST_ASSERT(kTest, cache.find_alternate(held, 0, op0.schema_hash, ShapeHash{0xDEAD}).is_none());
        // And exclude still excludes.
        CRUCIBLE_TEST_ASSERT(
            kTest,
            cache.find_alternate(held, 0, op0.schema_hash, op0.shape_hash, ConstRegionLink::some(::fixy::to(*region)))
                .is_none());
    });

    ::fixy::check::pass(kTest, "  test_find_alternate_tracks_live_plan: PASSED\n");
}

}  // namespace

}  // namespace test_region_cache

#include "test_region_cache_migration.cpp"
#include "test_region_cache_repeated.cpp"
#include "test_region_cache_switch.cpp"

int main() {
    using namespace test_region_cache;
    ::fixy::report(::fixy::Sink::Out, "test_region_cache:\n");
    // Each test of a refused pool runs its Vigil in a child process, so main
    // runs them first, while the test process has one thread.
    test_refused_region_at_an_alignment_records(kTest);
    test_region_with_no_room_for_its_pool_replays(kTest);
    test_refused_pool_at_a_switch_records(kTest);
    test_cache_dedup_and_cap();
    test_drop_ends_the_entry();
    test_insert_beside_keeps_the_waited_entries();
    test_find_alternate_tracks_live_plan();
    test_cache_miss_fallback();
    test_cache_switch_mid_iter();
    test_cache_data_migration();
    test_cache_repeated_switching();
    ::fixy::check::pass(kTest, "test_region_cache: all tests passed\n");
    return 0;
}
