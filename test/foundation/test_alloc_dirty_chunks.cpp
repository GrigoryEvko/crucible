// The dirty chunks of the chunk source of foundation/alloc/Window.h.
//
//   - A chunk with a live slot stays owned, and the release gives
//     live_slots.  When each slot of its slabs is free, the release gives the
//     chunk to the dirty stack of the node: the entry and the record name no
//     heap, and the record is dirty in the life of its last owner.
//   - A built unit whose record names no class holds no block, so the census
//     counts it free beside a unit with each slot free, and a unit with a
//     live slot beside it still keeps the chunk owned.
//   - A chunk of large runs goes dirty only when each unit is free.
//   - The take of a dirty chunk starts a new life for the new owner: the
//     generation steps, the record is owned, the built units are clear, the
//     entry names the new owner, a CheckedBuilt of the old life reads as
//     ended, and the start of a slab builds its unit again.  A stack that
//     gave its last chunk gives none.
//   - A dirty chunk is poisoned in a build with AddressSanitizer, from its
//     first byte to its last, and the take unpoisons it.
//   - A chunk on the stack of another node comes only from the take of
//     another node.
//   - Eight threads each send one chunk through the dirty stack of one node
//     many times.  Each take ends one life, so the generations of the chunks
//     sum to the count of the takes.  The tsan preset runs it with no
//     suppression.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Window.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Immortal.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/NumaNode.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

constexpr std::size_t kWindowBytes = std::size_t{4} << 30;
constexpr std::uint32_t kCycles = 2000;
constexpr std::uint32_t kThreads = 8;

inline constexpr os::NumaNodeId kNodeZero{core::Index<os::kMaxNumaNodes>{core::StaticIndex<0>{}}};
inline constexpr os::NumaNodeId kNodeOne{core::Index<os::kMaxNumaNodes>{core::StaticIndex<1>{}}};

[[nodiscard]] alloc::Window reserve_test_window() noexcept {
    alloc::WindowDiagnostic diagnostic{};
    return alloc::reserve_window(os::ReserveCap{kWindowBytes}, core::to(diagnostic))
        .expect("the ladder gives a window of 4 GiB under the cap");
}

// The start of the next chunk of the source for the heap.
[[nodiscard]] alloc::OwnedChunk start_next_chunk(alloc::ChunkSource& source, alloc::HeapId heap) noexcept {
    alloc::ClaimedChunk claim = source.claim_chunk().expect("the window of the test holds a chunk");
    source.commit_extent_of(claim.chunk()).expect("the kernel commits the extent of the test");
    return source.start_chunk(std::move(claim), alloc::owner_entry_of(heap))
        .expect("the kernel commits the record of the chunk");
}

[[nodiscard]] alloc::AddressWord inside_of(alloc::ChunkSource const& source, alloc::ChunkIndex chunk) noexcept {
    return alloc::AddressWord{static_cast<std::uint64_t>(source.record().address_of(chunk)) + 4096};
}

void release_needs_each_slot_free(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    alloc::HeapId const heap{3};
    alloc::OwnedChunk const owned = start_next_chunk(source, heap);
    alloc::ChunkBuilt const chunk_built = alloc::ChunkVoucher::chunk_of(owned);
    alloc::SizeClass const size_class = alloc::SizeClass::constant<3>();
    auto const slab = source.slab_view().at(
        source.start_slab(owned, alloc::UnitIndex{core::StaticIndex<0>{}}).expect("the kernel commits the slab"));
    slab->set_size_class(size_class);
    std::uint32_t const slots = alloc::slab_slots(size_class);
    slab->set_free_count(alloc::SlabSlotCount{core::wrapping_narrow<std::uint16_t>(slots - 1)});
    bool const is_refused =
        source.release_chunk(owned, kNodeZero)
            .match([](core::Unit) noexcept { return false; },
                   [](alloc::ChunkRelease reason) noexcept { return reason == alloc::ChunkRelease::live_slots; });
    auto const meta = source.chunk_view().at(chunk_built);
    CRUCIBLE_TEST_ASSERT(test, is_refused && meta->state().is_in<alloc::ChunkOwned>());
    slab->set_free_count(alloc::SlabSlotCount{core::wrapping_narrow<std::uint16_t>(slots)});
    source.release_chunk(owned, kNodeZero).expect("each slot of the chunk is free");
    CRUCIBLE_TEST_ASSERT(test, meta->state().is_in<alloc::ChunkDirty>()
                                   && meta->live_generation() == alloc::LiveGeneration{0U});
    CRUCIBLE_TEST_ASSERT(test, meta->owner() == alloc::ChunkOwner::none);
    CRUCIBLE_TEST_ASSERT(test, source.record().chunk_map().owner_of(inside_of(source, owned.chunk()))
                                   == alloc::ChunkOwner::none);
    pass(test, "  release_needs_each_slot_free: PASSED\n");
}

// The unit 0 is built and names no class, as the record of a unit reads
// between its start and the start of its bitmap.  The unit 1 has a class.
void unit_with_no_class_counts_free(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    alloc::OwnedChunk const owned = start_next_chunk(source, alloc::HeapId{3});
    auto const unnamed = source.slab_view().at(
        source.start_slab(owned, alloc::UnitIndex{core::StaticIndex<0>{}}).expect("the kernel commits the slab"));
    auto const named = source.slab_view().at(
        source.start_slab(owned, alloc::UnitIndex{core::StaticIndex<1>{}}).expect("the kernel commits the slab"));
    CRUCIBLE_TEST_ASSERT(test, unnamed->size_class().is_none() && unnamed->free_count().raw() == 0);
    alloc::SizeClass const size_class = alloc::SizeClass::constant<5>();
    std::uint32_t const slots = alloc::slab_slots(size_class);
    named->set_size_class(size_class);
    named->set_free_count(alloc::SlabSlotCount{core::wrapping_narrow<std::uint16_t>(slots - 1)});
    CRUCIBLE_TEST_ASSERT(test, source.release_chunk(owned, kNodeZero).is_err());
    named->set_free_count(alloc::SlabSlotCount{core::wrapping_narrow<std::uint16_t>(slots)});
    source.release_chunk(owned, kNodeZero).expect("the unnamed unit holds no block, and the named one each slot free");
    CRUCIBLE_TEST_ASSERT(
        test, source.chunk_view().at(alloc::ChunkVoucher::chunk_of(owned))->state().is_in<alloc::ChunkDirty>());
    pass(test, "  unit_with_no_class_counts_free: PASSED\n");
}

void large_runs_need_each_unit_free(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    alloc::OwnedChunk const owned = start_next_chunk(source, alloc::HeapId{4});
    auto const meta = source.chunk_view().at(alloc::ChunkVoucher::chunk_of(owned));
    meta->set_role(alloc::ChunkRole::large_runs);
    meta->set_free_units(alloc::UnitMap{~std::uint32_t{0} - 1U});
    CRUCIBLE_TEST_ASSERT(test, source.release_chunk(owned, kNodeZero).is_err());
    meta->set_free_units(alloc::kAllUnitsFree);
    source.release_chunk(owned, kNodeZero).expect("each unit of the chunk is free");
    CRUCIBLE_TEST_ASSERT(test, meta->state().is_in<alloc::ChunkDirty>());
    pass(test, "  large_runs_need_each_unit_free: PASSED\n");
}

void take_starts_a_new_life(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    alloc::HeapId const old_heap{5};
    alloc::HeapId const new_heap{6};
    alloc::UnitIndex const unit{core::StaticIndex<2>{}};
    alloc::OwnedChunk const owned = start_next_chunk(source, old_heap);
    alloc::ChunkBuilt const chunk_built = alloc::ChunkVoucher::chunk_of(owned);
    static_cast<void>(source.start_slab(owned, unit).expect("the kernel commits the slab"));
    alloc::CheckedBuilt<alloc::ChunkMeta, alloc::ChunkRecordTag> const old_life =
        source.chunk_view().checked(chunk_built);
    source.release_chunk(owned, kNodeZero).expect("a fresh slab holds each slot free");
    alloc::OwnedChunk const taken =
        source.take_dirty_chunk(kNodeZero, alloc::owner_entry_of(new_heap)).expect("the stack holds the chunk");
    auto const meta = source.chunk_view().at(chunk_built);
    CRUCIBLE_TEST_ASSERT(test, taken.chunk() == owned.chunk() && meta->owner() == alloc::owner_entry_of(new_heap));
    CRUCIBLE_TEST_ASSERT(test, meta->state().is_in<alloc::ChunkOwned>()
                                   && meta->live_generation() == alloc::LiveGeneration{1U});
    CRUCIBLE_TEST_ASSERT(test,
                         meta->built_units() == alloc::BuiltUnits{} && source.chunk_view().check(old_life).is_none());
    alloc::WindowRecord const record = source.record();
    alloc::AddressWord const inside = inside_of(source, owned.chunk());
    CRUCIBLE_TEST_ASSERT(test, record.chunk_map().owned_chunk_of(inside, record.base(), new_heap).is_some());
    CRUCIBLE_TEST_ASSERT(test, record.chunk_map().owned_chunk_of(inside, record.base(), old_heap).is_none());
    CRUCIBLE_TEST_ASSERT(test, source.start_slab(taken, unit).is_ok());
    CRUCIBLE_TEST_ASSERT(test, source.take_dirty_chunk(kNodeZero, alloc::owner_entry_of(new_heap)).is_none());
    pass(test, "  take_starts_a_new_life: PASSED\n");
}

// A dirty chunk is poisoned from its first byte to its last in a build with
// AddressSanitizer, and the take unpoisons it.
void dirty_chunk_is_poisoned(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    alloc::OwnedChunk const owned = start_next_chunk(source, alloc::HeapId{7});
    std::uintptr_t const first{static_cast<std::uint64_t>(source.record().address_of(owned.chunk()))};
    std::uintptr_t const last = first + alloc::kChunkBytes - 1;
    CRUCIBLE_TEST_ASSERT(test, !os::is_poisoned_at(first) && !os::is_poisoned_at(last));
    source.release_chunk(owned, kNodeZero).expect("a new chunk holds no slab");
    CRUCIBLE_TEST_ASSERT(test, os::is_poisoned_at(first) == os::kPoisonEndsAccess);
    CRUCIBLE_TEST_ASSERT(test, os::is_poisoned_at(last) == os::kPoisonEndsAccess);
    alloc::OwnedChunk const taken =
        source.take_dirty_chunk(kNodeZero, alloc::owner_entry_of(alloc::HeapId{8})).expect("the stack holds the chunk");
    CRUCIBLE_TEST_ASSERT(test, taken.chunk() == owned.chunk());
    CRUCIBLE_TEST_ASSERT(test, !os::is_poisoned_at(first) && !os::is_poisoned_at(last));
    pass(test, "  dirty_chunk_is_poisoned: PASSED\n");
}

void other_node_gives_its_chunk_only_to_a_take_of_another_node(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    alloc::OwnedChunk const owned = start_next_chunk(source, alloc::HeapId{7});
    source.release_chunk(owned, kNodeOne).expect("a new chunk holds no slab");
    alloc::ChunkOwner const taker = alloc::owner_entry_of(alloc::HeapId{8});
    CRUCIBLE_TEST_ASSERT(test, source.take_dirty_chunk(kNodeZero, taker).is_none());
    CRUCIBLE_TEST_ASSERT(test, source.take_dirty_chunk_of_other_node(kNodeOne, taker).is_none());
    alloc::OwnedChunk const taken =
        source.take_dirty_chunk_of_other_node(kNodeZero, taker).expect("the stack of node 1 holds the chunk");
    CRUCIBLE_TEST_ASSERT(test, taken.chunk() == owned.chunk());
    pass(test, "  other_node_gives_its_chunk_only_to_a_take_of_another_node: PASSED\n");
}

// The takes of the eight threads.
constinit core::Atomic<std::uint32_t> shared_takes{0};

// The work of one thread: start one chunk, then send a chunk through the
// dirty stack of node 0 kCycles times, and release the last one.  The thread
// pushed before each pop and pops after it, so each pop finds a chunk.
template <::foundation::brand::IsBrand Brand>
struct Cycler {
    alloc::HeapId heap;
    core::Ref<alloc::ChunkSource, Brand> shared_source;

    void operator()() const noexcept {
        alloc::ChunkSource& source = *shared_source;
        alloc::OwnedChunk mine = start_next_chunk(source, heap);
        for (std::uint32_t cycle = 0; cycle < kCycles; ++cycle) {
            source.release_chunk(mine, kNodeZero).expect("a chunk of the test holds no slab");
            mine = source.take_dirty_chunk(kNodeZero, alloc::owner_entry_of(heap))
                       .expect("the thread pushed a chunk before its pop");
        }
        source.release_chunk(mine, kNodeZero).expect("a chunk of the test holds no slab");
        static_cast<void>(shared_takes.fetch_add_acq_rel(kCycles));
    }
};

void threads_cycle_chunks_through_one_stack(TestRunnerCtx const& test) {
    core::Immortal<alloc::ChunkSource> held_source{};
    auto const shared_source = held_source.fill(reserve_test_window());
    Cycler one{alloc::HeapId{1}, shared_source};
    Cycler two{alloc::HeapId{2}, shared_source};
    Cycler three{alloc::HeapId{3}, shared_source};
    Cycler four{alloc::HeapId{4}, shared_source};
    Cycler five{alloc::HeapId{5}, shared_source};
    Cycler six{alloc::HeapId{6}, shared_source};
    Cycler seven{alloc::HeapId{7}, shared_source};
    Cycler eight{alloc::HeapId{8}, shared_source};
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, test, "the eight threads share the dirty stacks of one source on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(one), std::move(two),
                                         std::move(three), std::move(four), std::move(five), std::move(six),
                                         std::move(seven), std::move(eight))
        .expect("the host starts the eight threads of the test");
    // The stack holds the eight chunks.  Each take of the census ends one more
    // life, so the generations sum to the takes of the threads and these.
    alloc::ChunkSource& source = *shared_source;
    std::uint64_t generations = 0;
    for (std::uint32_t taken = 0; taken < kThreads; ++taken) {
        alloc::OwnedChunk const chunk = source.take_dirty_chunk(kNodeZero, alloc::owner_entry_of(alloc::HeapId{9}))
                                            .expect("the stack holds the chunk of each thread");
        generations += source.chunk_view().at(alloc::ChunkVoucher::chunk_of(chunk))->live_generation().raw();
    }
    CRUCIBLE_TEST_ASSERT(test, source.take_dirty_chunk(kNodeZero, alloc::owner_entry_of(alloc::HeapId{9})).is_none());
    CRUCIBLE_TEST_ASSERT(test, source.claimed_chunks().raw() == kThreads);
    CRUCIBLE_TEST_ASSERT(test, shared_takes.load_acquire() == kThreads * kCycles);
    CRUCIBLE_TEST_ASSERT(test, generations == std::uint64_t{kThreads} * kCycles + kThreads);
    pass(test, "  threads_cycle_chunks_through_one_stack: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    release_needs_each_slot_free(test);
    unit_with_no_class_counts_free(test);
    large_runs_need_each_unit_free(test);
    take_starts_a_new_life(test);
    dirty_chunk_is_poisoned(test);
    other_node_gives_its_chunk_only_to_a_take_of_another_node(test);
    threads_cycle_chunks_through_one_stack(test);
    pass(test, "test_alloc_dirty_chunks: PASSED\n");
    return 0;
}
