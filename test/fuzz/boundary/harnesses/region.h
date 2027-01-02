#pragma once

// A region image from the object store or from a peer.  The loader either
// refuses the bytes or returns a region that every consumer may trust:
// each tensor descriptor and each plan slot is in range, the plan fits the
// pool the allocator will build for it, the stored content hash is the hash
// of the loaded operations, and the region writes back to an image that
// loads to the same region.

#include "../harness.h"
#include "tensor_meta_claims.h"

#include <crucible/MerkleDag.h>
#include <crucible/PoolAllocator.h>
#include <crucible/Serialize.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::fuzz::boundary {

// The most slots of a plan whose pairs claim_lives_trusted compares.
inline constexpr std::size_t kMostComparedSlots = 512;

// The lives of the slots, as a replay and a switch of region trust them.  A slot
// lives inside the region, and at each op that uses it.  Two internal slots that
// live at one op share no byte.  The claim compares each pair of slots, so it does
// not rest on the proof that the loader calls.
inline void claim_lives_trusted(HarnessName harness, const RegionNode& region, const MemoryPlan& plan) noexcept {
    const ::fixy::View<TensorSlot const> slots = plan.slots.view();
    std::size_t external_slots = 0;
    for (const TensorSlot& slot : slots) {
        if (slot.is_external) ++external_slots;
        CRUCIBLE_FUZZ_CLAIM(harness, slot.birth_op.raw() <= slot.death_op.raw());
        CRUCIBLE_FUZZ_CLAIM(harness, slot.death_op.raw() < region.num_ops());
    }
    CRUCIBLE_FUZZ_CLAIM(harness, plan.num_external == external_slots);

    std::uint32_t position = 0;
    const auto claim_used = [harness, slots, &position](SlotId sid) noexcept {
        if (!sid.is_valid()) return;
        const TensorSlot& slot = *slots.get(sid.raw()).expect("an op names a slot of the plan");
        CRUCIBLE_FUZZ_CLAIM(harness, slot.birth_op.raw() <= position && position <= slot.death_op.raw());
    };
    for (const TraceEntry& op : region.ops.view()) {
        for (const SlotId sid : op.input_slot_ids())
            claim_used(sid);
        for (const SlotId sid : op.output_slot_ids())
            claim_used(sid);
        ++position;
    }

    if (slots.size() > kMostComparedSlots) return;
    for (const TensorSlot& first : slots) {
        for (const TensorSlot& second : slots) {
            if (first.slot_id == second.slot_id || first.is_external || second.is_external) continue;
            const bool live_together =
                first.birth_op.raw() <= second.death_op.raw() && second.birth_op.raw() <= first.death_op.raw();
            const bool share_a_byte = first.offset_bytes < second.offset_bytes + second.nbytes
                                   && second.offset_bytes < first.offset_bytes + first.nbytes;
            CRUCIBLE_FUZZ_CLAIM(harness, !(live_together && share_a_byte && first.nbytes != 0 && second.nbytes != 0));
        }
    }
}

inline void claim_region_trusted(HarnessName harness, const RegionNode& region) noexcept {
    for (const DagRef<MemoryPlan const>& plan_ref : region.plan) {
        const MemoryPlan& plan = *plan_ref;
        const ::fixy::View<TensorSlot const> slots = plan.slots.view();
        CRUCIBLE_FUZZ_CLAIM(harness, plan.pool_bytes <= PoolAllocator::kMaxPoolBytes);
        claim_lives_trusted(harness, region, plan);
        for (const TensorSlot& slot : slots) {
            CRUCIBLE_FUZZ_CLAIM(harness, ::fixy::enum_from<ScalarType>(static_cast<std::int8_t>(slot.dtype)).is_some());
            CRUCIBLE_FUZZ_CLAIM(harness,
                                ::fixy::enum_from<DeviceType>(static_cast<std::int8_t>(slot.device_type)).is_some());
            CRUCIBLE_FUZZ_CLAIM(harness, ::fixy::enum_from<Layout>(static_cast<std::int8_t>(slot.layout)).is_some());
            if (!slot.is_external) {
                const ::fixy::Option<std::uint64_t> end = ::fixy::checked_add(slot.offset_bytes, slot.nbytes);
                CRUCIBLE_FUZZ_CLAIM(harness, end.is_some());
                CRUCIBLE_FUZZ_CLAIM(harness,
                                    end.match([&plan](std::uint64_t last) noexcept { return last <= plan.pool_bytes; },
                                              [] noexcept { return false; }));
                CRUCIBLE_FUZZ_CLAIM(harness, slot.offset_bytes % PoolAllocator::ALIGNMENT == 0);
            }
        }
    }
    for (const TraceEntry& op : region.ops.view()) {
        // The loader gives each op each array of its count.
        CRUCIBLE_FUZZ_CLAIM(harness, op.input_metas().size() == op.num_inputs());
        CRUCIBLE_FUZZ_CLAIM(harness, op.output_metas().size() == op.num_outputs());
        // Each op passed the validator of an entry of the ring: a schema hash
        // other than zero, and the counts of the ring.
        CRUCIBLE_FUZZ_CLAIM(harness, op.schema_hash.raw() != 0);
        CRUCIBLE_FUZZ_CLAIM(harness, op.num_inputs() <= kMaxOpInputs);
        CRUCIBLE_FUZZ_CLAIM(harness, op.num_outputs() <= kMaxOpOutputs);
        CRUCIBLE_FUZZ_CLAIM(harness, op.num_scalar_args() <= kScalarSlots);
        for (const TensorMeta& meta : op.input_metas())
            claim_meta_in_range(harness, meta);
        for (const TensorMeta& meta : op.output_metas())
            claim_meta_in_range(harness, meta);
    }
    CRUCIBLE_FUZZ_CLAIM(harness, region.content_hash == compute_content_hash(region.ops.view()));
}

// The plan of a seed region: no plan, or a plan of two slots.
enum class SeedPlan : std::uint8_t {
    none,
    two_slots,
};

// A region the way the recorder builds one: two operations with one input
// and one output each, and with a plan of two slots for SeedPlan::two_slots.
// The fault of the second slot of a seed plan, which the region holds as
// const once it links the plan.
enum class SeedSlotFault : std::uint8_t {
    none,
    past_pool,
    misaligned,
    shares_a_byte,
    dies_before_its_birth,
    dies_past_the_region,
    dies_before_its_use,
    counted_as_external
};

// The block size of each arena of the seeds and of each load.
inline constexpr ::fixy::Quantity<::fixy::unit::Byte, std::size_t> kRegionArenaBlock{std::size_t{1} << 20};

// The ops, their arrays, the region, the plan and its slots are in
// dag_arena, and one frame on it builds them.
[[nodiscard]] inline DagRef<RegionNode> build_seed_region(::fixy::BumpArena<DagArena>& dag_arena, SeedPlan seed_plan,
                                                          SeedSlotFault fault = SeedSlotFault::none) noexcept {
    return ::foundation::core::with_arena_frame(dag_arena, [seed_plan, fault](auto& frame) noexcept {
        const auto alloc = test_alloc();
        constexpr std::uint32_t kOps = 2;
        const bool has_plan = seed_plan == SeedPlan::two_slots;
        auto ops_run = make_op_run(alloc, frame, kOps);
        // A plain View of an arena run: the View carries no brand of its arena.
        const ::fixy::View<TraceEntry> ops = ops_run.view();
        for (std::uint32_t i = 0; i < kOps; ++i) {
            TraceEntry& op = *ops.get(i).expect("i is below kOps");
            op.schema_hash = SchemaHash{0xCAFE0000u + i};
            TensorMeta meta{};
            meta.set_shape(vector_tensor_shape(tensor_dim(16)));
            meta.dtype = ScalarType::Float;
            const auto input_metas_run = frame.array(alloc, 1, meta);
            const auto sources_run = frame.array(alloc, 1, StorageSource{});
            const auto input_slots_run = frame.array(alloc, 1, has_plan ? SlotId{0} : SlotId{});
            const auto holder = hold_op(ops_run, i);
            TraceEntry::set_inputs(frame, holder, input_metas_run, sources_run, input_slots_run);
            const auto output_metas_run = frame.array(alloc, 1, meta);
            const auto output_slots_run = frame.array(alloc, 1, SlotId{i});
            TraceEntry::set_outputs(frame, holder, output_metas_run, frame.array(alloc, 1, StorageSource{}),
                                    output_slots_run);
        }
        const auto region = make_region(alloc, frame, ops_run);
        if (has_plan) {
            const auto plan = frame.template make<MemoryPlan>(alloc);
            plan->pool_bytes = 2 * PoolAllocator::ALIGNMENT;
            plan->num_external = 0;
            plan->device_type = DeviceType::CPU;
            auto slots_run = frame.template array<TensorSlot>(alloc, 2, TensorSlot{});
            // A plain View of an arena run: the View carries no brand of its arena.
            const ::fixy::View<TensorSlot> slots = slots_run.view();
            std::uint32_t slot_index = 0;
            for (TensorSlot& slot : slots) {
                slot.offset_bytes = slot_index * PoolAllocator::ALIGNMENT;
                slot.nbytes = 64;
                slot.dtype = ScalarType::Float;
                slot.slot_id = SlotId{slot_index};
                // The op of the index writes the slot, and the last op ends its life.
                slot.birth_op = OpIndex{slot_index};
                slot.death_op = OpIndex{kOps - 1};
                ++slot_index;
            }
            TensorSlot& first = *slots.get(0).expect("the seed plan holds two slots");
            TensorSlot& second = *slots.get(1).expect("the seed plan holds two slots");
            if (fault == SeedSlotFault::past_pool) second.nbytes = std::uint64_t{1} << 40;
            if (fault == SeedSlotFault::misaligned) second.offset_bytes += 8;
            if (fault == SeedSlotFault::shares_a_byte) second.offset_bytes = 0;
            if (fault == SeedSlotFault::dies_before_its_birth) second.death_op = OpIndex{0};
            if (fault == SeedSlotFault::dies_past_the_region) second.death_op = OpIndex{kOps};
            // The op 1 reads the slot 0.
            if (fault == SeedSlotFault::dies_before_its_use) first.death_op = OpIndex{0};
            if (fault == SeedSlotFault::counted_as_external) plan->num_external = 1;
            frame.store(plan, &MemoryPlan::slots, slots_run);
            frame.store(region, &RegionNode::plan, plan);
        }
        return region.weaken();
    });
}

// A region of two ops with no plan: an op with the counts of tensors, and an op
// that reads its last output.
[[nodiscard]] inline DagRef<RegionNode> build_wide_region(::fixy::BumpArena<DagArena>& dag_arena, std::uint16_t inputs,
                                                          std::uint16_t outputs) noexcept {
    return ::foundation::core::with_arena_frame(dag_arena, [inputs, outputs](auto& frame) noexcept {
        const auto alloc = test_alloc();
        TensorMeta meta{};
        meta.set_shape(vector_tensor_shape(tensor_dim(16)));
        meta.dtype = ScalarType::Float;
        auto ops_run = make_op_run(alloc, frame, 2);
        const auto put_op = [&frame, &ops_run, &meta, alloc](std::size_t position, std::uint16_t input_count,
                                                             StorageSource source,
                                                             std::uint16_t output_count) noexcept {
            const auto holder = hold_op(ops_run, position);
            holder->schema_hash = SchemaHash{0xCAFE0000u + position};
            TraceEntry::set_inputs(frame, holder, frame.array(alloc, input_count, meta),
                                   frame.array(alloc, input_count, source), frame.array(alloc, input_count, SlotId{}));
            TraceEntry::set_outputs(frame, holder, frame.array(alloc, output_count, meta),
                                    frame.array(alloc, output_count, StorageSource{}),
                                    frame.array(alloc, output_count, SlotId{}));
        };
        put_op(0, inputs, StorageSource{}, outputs);
        // A source names no port past the last one of an op, so the reader of an
        // op with more outputs names the last port that a source can name.
        const std::uint16_t last_port = ::fixy::narrow<std::uint16_t>(::fixy::min(outputs, kMaxOpOutputs) - 1)
                                            .expect("an op with an output has a last port");
        put_op(1, 1, StorageSource::of_output(OpIndex{0}, last_port), 1);
        return make_region(alloc, frame, ops_run).weaken();
    });
}

// The image of a region, as the writer writes it.
[[nodiscard]] inline SeedBytes region_image(const RegionNode& region) noexcept {
    ::fixy::HeapArray<std::byte> blank = ::fixy::mint_heap_array(
        test_alloc(),
        ::fixy::HeapCount<std::byte>::expect_fits(region_image_size(region).raw(), "the image of a seed fits a layout"),
        std::byte{0});
    const auto [written, image] = ::fixy::with_mut(std::move(blank), [&region](auto run) noexcept {
        return serialize_region(::fixy::to(region), std::move(run));
    });
    return copy_seed(
        ::fixy::View<std::byte const>{image.view()}.window(0, written).expect("the writer writes inside its image"));
}

// Offsets of fields in a region image: the 32-byte header, then the op
// count, the first schema, the measured time and the variant, then the
// plan flag.
inline constexpr std::size_t kImageContentHashOffset = 24;
inline constexpr std::size_t kImageHasPlanOffset = 52;

// Images that an earlier loader accepted although they break a claim of the
// region type.  The loader must refuse each one.  They go after the seeds of
// seeds.
inline void add_region_regressions(SeedList& seeds) noexcept {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(kRegionArenaBlock);

    // The header states a content hash that is not the hash of the ops.
    SeedBytes wrong_hash = region_image(*build_seed_region(dag_arena, SeedPlan::none));
    wrong_hash.update(kImageContentHashOffset, [](std::byte& hash_byte) noexcept {
        hash_byte = static_cast<std::byte>(static_cast<unsigned>(hash_byte) ^ 0x01U);
    });
    add_seed(seeds, std::move(wrong_hash));

    // The plan flag holds a byte that is no value of a bool.
    SeedBytes bad_bool = region_image(*build_seed_region(dag_arena, SeedPlan::none));
    bad_bool.set(kImageHasPlanOffset, std::byte{0x02});
    add_seed(seeds, std::move(bad_bool));

    // A slot reaches past the pool, and a slot starts off the alignment.
    // The pool allocator aborts on either one.  With each other fault, a replay
    // would read or write the bytes of another slot, or a count would be wrong.
    for (const SeedSlotFault fault : ::fixy::FixedArray<SeedSlotFault, 7>{
             SeedSlotFault::past_pool, SeedSlotFault::misaligned, SeedSlotFault::shares_a_byte,
             SeedSlotFault::dies_before_its_birth, SeedSlotFault::dies_past_the_region,
             SeedSlotFault::dies_before_its_use, SeedSlotFault::counted_as_external})
        add_seed(seeds, region_image(*build_seed_region(dag_arena, SeedPlan::two_slots, fault)));

    // One input and one output past the ports that a source names.
    add_seed(seeds, region_image(*build_wide_region(dag_arena, kMaxOpInputs + 1, 1)));
    add_seed(seeds, region_image(*build_wide_region(dag_arena, 1, kMaxOpOutputs + 1)));
}

[[nodiscard]] inline SeedList seeds_region() noexcept {
    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(kRegionArenaBlock);
    SeedList seeds = empty_seed_list();
    add_seed(seeds, region_image(*build_seed_region(dag_arena, SeedPlan::none)));
    add_seed(seeds, region_image(*build_seed_region(dag_arena, SeedPlan::two_slots)));
    // Ops past 32 tensors, past 64, and with the most of them.
    for (const std::uint16_t count : ::fixy::FixedArray<std::uint16_t, 3>{33, 65, kMaxOpInputs}) {
        add_seed(seeds, region_image(*build_wide_region(dag_arena, count, 1)));
        add_seed(seeds, region_image(*build_wide_region(dag_arena, 1, count)));
    }
    add_region_regressions(seeds);
    return seeds;
}

inline void run_region(::fixy::View<std::byte const> bytes) noexcept {
    // Fuzz inputs stay small.  The cap keeps one input from spending the
    // whole run in one arena, and the loader's own ceiling is far above it.
    constexpr std::size_t kMaxInputBytes = std::size_t{1} << 20;
    const ::fixy::View<std::byte const> input =
        bytes.size() > kMaxInputBytes ? bytes.window(0, kMaxInputBytes).expect("the cap is inside the input") : bytes;

    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kRegionArenaBlock);
    const auto alloc = test_alloc();
    const ::fixy::Option<LoadedRegionNode> loaded = deserialize_region(alloc, input, arena).ok();
    for (const LoadedRegionNode& loaded_region : loaded) {
        const RegionNode& region = *loaded_region.value();
        claim_region_trusted(as_harness("region"), region);

        // The loaded region writes back to an image that loads to the same
        // region: the loader keeps every field the writer reads.
        ::fixy::HeapArray<std::byte> blank = ::fixy::mint_heap_array(
            alloc,
            ::fixy::HeapCount<std::byte>::expect_fits(input.size() + 4096, "the count of the test fits a layout"),
            std::byte{0});
        const auto [written, image] = ::fixy::with_mut(std::move(blank), [&region](auto run) noexcept {
            return serialize_region(::fixy::to(region), std::move(run));
        });
        CRUCIBLE_FUZZ_CLAIM("region", written > 0);
        const ::fixy::Option<LoadedRegionNode> reloaded =
            deserialize_region(alloc, image.view().window(0, written).expect("the writer writes inside its image"),
                               arena)
                .ok();
        CRUCIBLE_FUZZ_CLAIM("region", reloaded.is_some());
        for (const LoadedRegionNode& reloaded_region : reloaded) {
            const RegionNode& again = *reloaded_region.value();
            CRUCIBLE_FUZZ_CLAIM("region", again.num_ops() == region.num_ops());
            CRUCIBLE_FUZZ_CLAIM("region", again.content_hash == region.content_hash);
            CRUCIBLE_FUZZ_CLAIM("region", again.merkle_hash == region.merkle_hash);
        }
    }
}

}  // namespace crucible::fuzz::boundary
