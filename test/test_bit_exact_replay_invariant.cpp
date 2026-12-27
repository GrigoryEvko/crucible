// The DetSafe axiom, as a gate: same(inputs) => same(outputs).
//
// misc/GUIDE.md §XIII names this test first among the load-bearing suite and
// says that if it reddens, the work stops, because a red line here means
// hidden state entered the pipeline.  It did not exist.  Every other
// determinism check in the tree is a negative-compile fixture about a
// recipe tier, which is a different claim: those say a type cannot ask
// for a relaxed reduction, not that the pipeline produces the same bytes
// twice.
//
// Three legs, each a property rather than a restatement of the last run.
//
//   1  Address independence.  The same computation is described twice with
//      different data_ptr values, out of two separate arenas, in an order
//      that puts the second build at a different address.  Each region's
//      content hash, and the merkle hash over them, must come out equal
//      between the two builds.  This is the property that
//      makes content addressing work at all (§L7): a region is the same
//      region when the computation is the same, wherever its tensors
//      happen to live.  A data_ptr absorbed into the fold would break it,
//      and the fold is where a well-meant edit would put one.
//
//   2  The reference pin.  Both builds must equal a committed hash.  Leg 1
//      alone cannot see a change to the fold's seed, to the order of its
//      operands, to the SIMD dimension hash, or to the traversal that
//      feeds it: those move both sides together.  A count cannot pin this
//      and neither can a self-comparison.  The hash is the content, so the
//      pin is the hash.
//
//      A legitimate change to the format reddens this test.  That is the
//      point.  The constant is updated in the same commit that changes the
//      format, by someone who has said why, and every federation cache
//      keyed on the old value is then known to be stale rather than
//      silently wrong.
//
//   3  Plan determinism.  The same slot set yields the same pool size and
//      the same offset for every slot, twice, and equals a committed
//      reference.  §L3 rests on this: same DFG, same plan, same addresses,
//      so the same kernel sees the same alignment and the same aliasing on
//      every run and on every machine.
//
// Why the verdict is an exit code.  This file uses no assertion macro.
// CRUCIBLE_PRE follows the contract semantic of the build, and the ignore
// semantic makes it an assumption with no check.  So a test written with
// it proves less as the build gets closer to what ships.
// A determinism gate has to mean the same thing in the debug build, in a
// contracts-stripped release build, and in a profile-guided build, where
// the optimizer has reordered blocks and re-laid every branch from
// measured counts.  Each check here is an explicit branch with its own
// exit code, the way test_serialize_release_gate.cpp does it and for the
// same reason.
//
// What this test does not cover, so that nobody reads more into a green
// line than it earns.  It is one process on one host.  It does not compare
// across machines, across vendors, or across a reshard — those are
// cross_vendor_step_invariant and fleet_reshard_replay, and both need
// hardware this tree cannot reach yet.  It does not cover the recording
// path's own inputs: it starts from a TraceEntry array it builds itself,
// so a recorder that captured the wrong metadata would still pass.

#include <crucible/BackgroundThread.h>
#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "foundation/golden_digest.h"
#include "plan_rig.h"

#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>

namespace {

using crucible::CallsiteHash;
using crucible::DeviceType;
using crucible::Layout;
using crucible::MemoryPlan;
using crucible::StorageSource;
using crucible::OpIndex;
using crucible::ScalarType;
using crucible::SchemaHash;
using crucible::ScopeHash;
using crucible::ShapeHash;
using crucible::SlotId;
using crucible::TensorMeta;
using crucible::TensorSlot;
using crucible::TraceEntry;

constexpr uint32_t kNumOps = 64;
constexpr uint32_t kNumSlots = 12;

// A counter-based generator, so the trace is a pure function of its index
// and of nothing else.  A seeded stateful RNG would also be reproducible,
// but this cannot drift when the loop order changes, which is exactly the
// kind of change the test is here to survive.
[[nodiscard]] constexpr uint64_t mix(uint64_t value) noexcept {
    value ^= value >> 33;
    value *= 0xFF51AFD7ED558CCDULL;
    value ^= value >> 33;
    value *= 0xC4CEB9FE1A85EC53ULL;
    value ^= value >> 33;
    return value;
}

// `data_ptr_base` is the only thing that differs between the two builds.
// It stands for the run-to-run variation the allocator produces, and the
// hashes must not see it.  The arrays of each op are in the arena of the
// frame of the ops.
template <class Fresh>
void build_ops(::foundation::effects::Test ctx, crucible::DagFrame<Fresh>& frame,
               crucible::DagFrameRun<TraceEntry, Fresh>& ops_run, uint64_t data_ptr_base) noexcept {
    for (uint32_t op_index = 0; op_index < kNumOps; op_index++) {
        const auto op = crucible::hold_op(ops_run, op_index);
        TraceEntry& entry = *op;
        const uint64_t seed = mix(op_index);

        entry.schema_hash = SchemaHash{seed | 1u};
        entry.shape_hash = ShapeHash{mix(seed)};
        entry.scope_hash = ScopeHash{mix(seed ^ 0x11)};
        entry.callsite_hash = CallsiteHash{mix(seed ^ 0x22)};
        const uint16_t num_inputs = static_cast<uint16_t>(1 + (seed % 3));
        const uint16_t num_scalars = static_cast<uint16_t>(seed % 3);
        entry.grad_enabled = ((seed & 0x100) != 0);

        auto metas_run = frame.template array<TensorMeta>(ctx.alloc, num_inputs, TensorMeta{});
        // A plain View of an arena run: the View carries no brand of its arena.
        const ::fixy::View<TensorMeta> metas = metas_run.view();
        for (uint16_t input_index = 0; input_index < num_inputs; input_index++) {
            TensorMeta& meta =
                *metas.get(input_index).expect("a test reads an element at or past the count of its View");
            meta = TensorMeta{};
            meta.dtype = ScalarType::Float;
            meta.device_type = DeviceType::CUDA;
            meta.device_idx = 0;
            ::fixy::FixedArray<crucible::TensorDim, crucible::kMaxTensorNDim> sizes = crucible::zero_tensor_dims();
            ::fixy::FixedArray<crucible::TensorDim, crucible::kMaxTensorNDim> strides = crucible::zero_tensor_dims();
            for (uint8_t dim = 0; dim < 4; dim++) {
                const uint64_t dim_seed = mix(seed ^ (uint64_t{input_index} << 8) ^ (uint64_t{dim} << 16));
                const crucible::TensorDimArray::LaneIndex lane =
                    crucible::TensorDimArray::LaneIndex::check(dim).expect("the rank is 4");
                sizes.set(lane, crucible::tensor_dim(static_cast<int64_t>(8 + (dim_seed % 256))));
                strides.set(lane, crucible::tensor_dim(static_cast<int64_t>(1 + (dim_seed % 64))));
            }
            meta.set_shape(crucible::mint_tensor_shape(
                               crucible::TensorSizes{sizes.view().window(0, 4).expect("the rank 4 is at most 8")},
                               crucible::TensorStrides{strides.view().window(0, 4).expect("the rank 4 is at most 8")})
                               .expect("a shape of rank 4"));
            // The address differs between the two builds, on purpose.
            const std::uintptr_t address = data_ptr_base + (uint64_t{op_index} * 64 + input_index) * 4096;
            meta.data_ptr = crucible::external_data_ptr(std::bit_cast<void*>(address));
        }
        const auto sources_run = frame.template array<StorageSource>(ctx.alloc, num_inputs, StorageSource{});
        const auto input_slots_run = frame.template array<SlotId>(ctx.alloc, num_inputs, SlotId{});
        TraceEntry::set_inputs(frame, op, metas_run, sources_run, input_slots_run);
        const auto output_metas_run = frame.template array<TensorMeta>(ctx.alloc, 1, TensorMeta{});
        const auto output_slots_run = frame.template array<SlotId>(ctx.alloc, 1, SlotId{});
        TraceEntry::set_outputs(frame, op, output_metas_run,
                                frame.template array<StorageSource>(ctx.alloc, 1, StorageSource{}), output_slots_run);

        auto scalars_run = frame.template array<int64_t>(ctx.alloc, num_scalars, int64_t{0});
        // A plain View of an arena run: the View carries no brand of its arena.
        const ::fixy::View<int64_t> scalars = scalars_run.view();
        for (uint16_t scalar_index = 0; scalar_index < num_scalars; scalar_index++) {
            *scalars.get(scalar_index).expect("a test reads an element at or past the count of its View") =
                static_cast<int64_t>(mix(seed ^ (uint64_t{scalar_index} << 32)) % 4096);
        }
        TraceEntry::set_scalar_args(frame, op, scalars_run);
    }
}

void build_slots(::fixy::View<TensorSlot> slots) noexcept {
    uint32_t slot_index = 0;
    for (TensorSlot& slot : slots) {
        const uint64_t seed = mix(0x5107ULL ^ slot_index);
        const uint32_t birth = static_cast<uint32_t>(seed % 32);
        slot = TensorSlot{.offset_bytes = 0,
                          .nbytes = 256 + (seed % 8) * 512,
                          .birth_op = OpIndex{birth},
                          .death_op = OpIndex{birth + 1 + static_cast<uint32_t>((seed >> 8) % 24)},
                          .dtype = ScalarType::Float,
                          .device_type = DeviceType::CPU,
                          .device_idx = 0,
                          .layout = Layout::Strided,
                          .is_external = ((seed & 0x10000) != 0),
                          .pad = {},
                          .slot_id = SlotId{slot_index},
                          .pad2 = {}};
        slot_index++;
    }
}

struct Built {
    uint64_t head_content_hash = 0;
    uint64_t tail_content_hash = 0;
    uint64_t merkle_hash = 0;
    uint64_t pool_bytes = 0;
    uint32_t num_slots = 0;
    uint32_t num_external = 0;
    uint64_t offsets[kNumSlots]{};
    // The fold of golden_digest.h over the offset of each slot of the plan.
    uint64_t offset_digest = ::crucible::test::golden::kFnvOffset;
};

// Two regions, chained.  For a lone region compute_merkle_hash returns the
// content hash unchanged — correct for a leaf, and it makes a merkle pin on
// one region a second copy of the content pin rather than a second pin.
// Chaining makes the fold do its work (fmix64 of the head's content against
// the tail's merkle hash), which is the O(1) subtree equality §L7 rests on,
// and main() checks that the two values actually came out different so this
// cannot silently decay back into one pin.
[[nodiscard]] Built build_once(::foundation::effects::Test ctx, uint64_t data_ptr_base) noexcept {
    using Bytes = ::fixy::Quantity<::fixy::unit::Byte, size_t>;
    ::fixy::BumpArena<crucible::DagArena> arena = ::fixy::mint_bump_arena<crucible::DagArena>(Bytes{size_t{1} << 20});
    ::fixy::BumpArena<crucible::DagArena> dag_arena =
        ::fixy::mint_bump_arena<crucible::DagArena>(Bytes{size_t{1} << 20});

    // One frame on the arena of the regions builds the ops, the two regions
    // and the plan.
    return ::foundation::core::with_arena_frame(dag_arena, [ctx, &arena, data_ptr_base](auto& frame) noexcept {
        auto ops_run = crucible::make_op_run(ctx.alloc, frame, kNumOps);
        build_ops(ctx, frame, ops_run, data_ptr_base);

        constexpr uint32_t kSplit = kNumOps / 2;
        const auto head = crucible::make_region(
            ctx.alloc, frame,
            ops_run.window(::fixy::RunStart{::fixy::ElementCount{0}}, ::fixy::ElementCount{kSplit})
                .expect("the head is in the ops"));
        const auto tail = crucible::make_region(
            ctx.alloc, frame,
            ops_run.window(::fixy::RunStart{::fixy::ElementCount{kSplit}}, ::fixy::ElementCount{kNumOps - kSplit})
                .expect("the tail is in the ops"));
        frame.store(head, &crucible::TraceNode::next, tail);

        auto slots_run = arena.array<TensorSlot>(ctx.alloc, kNumSlots, TensorSlot{});
        // A plain View of an arena run: the View carries no brand of its arena.
        const ::fixy::View<TensorSlot> slots = slots_run.view();
        build_slots(slots);
        // The planner packs a copy of the slots in the arena of the regions, and
        // the head links that plan.
        frame.store(head, &crucible::RegionNode::plan,
                    crucible::test::plan_in_frame(ctx.alloc, frame, slots_run.view())
                        .expect("the slots of the test fit in 64 bits"));
        crucible::recompute_merkle(*head);

        Built out;
        out.head_content_hash = head->content_hash.raw();
        out.tail_content_hash = tail->content_hash.raw();
        out.merkle_hash = head->merkle_hash.raw();
        for (const crucible::DagRef<MemoryPlan const>& plan : head->plan) {
            out.pool_bytes = plan->pool_bytes;
            out.num_slots = plan->num_slots();
            out.num_external = plan->num_external;
            for (uint32_t slot_index = 0; slot_index < out.num_slots && slot_index < kNumSlots; slot_index++) {
                out.offsets[slot_index] =
                    plan->slots.view().get(slot_index).expect("the plan holds this slot")->offset_bytes;
            }
            for (TensorSlot const& slot : plan->slots.view()) {
                out.offset_digest = ::crucible::test::golden::fold_output(out.offset_digest, slot.offset_bytes);
            }
        }
        return out;
    });
}

// The digest of the outputs of a build: the three hashes, the size of the
// pool, the counts of the slots and the offset of each slot.
[[nodiscard]] uint64_t digest_of(Built const& built) noexcept {
    using ::crucible::test::golden::fold_output;
    uint64_t digest = fold_output(::crucible::test::golden::kFnvOffset, built.head_content_hash);
    digest = fold_output(digest, built.tail_content_hash);
    digest = fold_output(digest, built.merkle_hash);
    digest = fold_output(digest, built.pool_bytes);
    digest = fold_output(digest, uint64_t{built.num_slots});
    digest = fold_output(digest, uint64_t{built.num_external});
    return fold_output(digest, built.offset_digest);
}

// The committed reference.  Printed by this test when it disagrees, so a
// deliberate format change can be read off a failing run rather than
// recomputed by hand.  The three hashes moved on 2026-11-16, when each op
// folds the tags of its scalars, and again when each op folds its depth, the
// producer of each input and its outputs, with no slot id.  They moved again
// when the word of each tensor folds its rank, its layout, its two value bits
// and its storage offset.  They moved again when the word of a tensor takes
// its element type as one byte (version 20 of the image): the output of each
// op is a default meta of the element type Undefined, whose word changed.
// They moved again when each op folds its guard word after its schema
// (version 22 of the image), with the pool bytes at 12544 before and after.
// The pool moved from 12544 to 11008 bytes with the packing that sorts the
// slots by their size, and no hash moved, because no hash reads an offset.
// The hashes moved again when each input folds its source in place of its producer
// op, and each output folds its source (version 26 of the image), with the same
// pool bytes.
// They moved again when the word of a tensor takes an independent constant for
// each lane (version 27 of the image), with the same pool bytes.
// They moved again when a tensor and its source fold in one step (version 28 of
// the image), with the same pool bytes.
// The two builds agreed before and after, so no hidden state moved them.
constexpr uint64_t kReferenceHeadContentHash = 0x5c5840cdfe935eaeULL;
constexpr uint64_t kReferenceTailContentHash = 0x8d9d1a248d5c4b43ULL;
constexpr uint64_t kReferenceMerkleHash = 0x8e15a64082ee0fb8ULL;
constexpr uint64_t kReferencePoolBytes = 11008;

}  // namespace

int main() {
    auto ctx = ::foundation::effects::testing::test();

    // Two different address bases, two arenas, second built after the first
    // so it cannot land where the first did.
    const Built first = build_once(ctx, 0x7F0000000000ULL);
    const Built second = build_once(ctx, 0x2A0000000000ULL);

    // Leg 1: address independence.
    if (first.head_content_hash != second.head_content_hash || first.tail_content_hash != second.tail_content_hash) {
        std::fprintf(stderr,
                     "content hash depends on where the tensors live: 0x%016llx vs 0x%016llx.\n"
                     "The two builds describe the same computation and differ only in data_ptr, so a "
                     "difference here means an address reached the content fold and content addressing "
                     "is broken: two identical computations would miss each other in the KernelCache.\n",
                     static_cast<unsigned long long>(first.head_content_hash),
                     static_cast<unsigned long long>(second.head_content_hash));
        return 2;
    }
    if (first.merkle_hash != second.merkle_hash) {
        std::fprintf(stderr, "merkle hash depends on address: 0x%016llx vs 0x%016llx\n",
                     static_cast<unsigned long long>(first.merkle_hash),
                     static_cast<unsigned long long>(second.merkle_hash));
        return 3;
    }

    // Leg 3, first half: the plan is a function of the slots alone.
    if (first.pool_bytes != second.pool_bytes || first.num_slots != second.num_slots
        || first.num_external != second.num_external) {
        std::fprintf(stderr,
                     "memory plan differs between two builds of the same slot set: pool %llu vs %llu, "
                     "slots %u vs %u, external %u vs %u\n",
                     static_cast<unsigned long long>(first.pool_bytes),
                     static_cast<unsigned long long>(second.pool_bytes), first.num_slots, second.num_slots,
                     first.num_external, second.num_external);
        return 4;
    }
    for (uint32_t slot_index = 0; slot_index < first.num_slots && slot_index < kNumSlots; slot_index++) {
        if (first.offsets[slot_index] != second.offsets[slot_index]) {
            std::fprintf(stderr,
                         "slot %u lands at a different offset on the second build: %llu vs %llu.\n"
                         "§L3 promises the same DFG produces the same addresses, so a kernel would see "
                         "different alignment on two runs of one program.\n",
                         slot_index, static_cast<unsigned long long>(first.offsets[slot_index]),
                         static_cast<unsigned long long>(second.offsets[slot_index]));
            return 5;
        }
    }

    // A hash of zero is what a default-constructed node carries, so it can
    // never be a real answer, and it would make the pin below vacuous.
    if (first.head_content_hash == 0 || first.tail_content_hash == 0 || first.merkle_hash == 0) {
        std::fprintf(stderr, "a content or merkle hash is zero — the pipeline produced no hash at all\n");
        return 6;
    }
    // The chain fold has to have folded.  If the merkle hash ever equals the
    // head's content hash again, the two regions stopped being linked and the
    // merkle pin below silently became a copy of the content pin.
    if (first.merkle_hash == first.head_content_hash) {
        std::fprintf(stderr, "the merkle hash equals the head content hash, so the chain fold did nothing and the "
                             "merkle pin is not an independent pin\n");
        return 8;
    }

    // Leg 2: the reference pin.
    if (first.head_content_hash != kReferenceHeadContentHash || first.tail_content_hash != kReferenceTailContentHash
        || first.merkle_hash != kReferenceMerkleHash || first.pool_bytes != kReferencePoolBytes) {
        std::fprintf(
            stderr,
            "the pipeline no longer produces the committed bytes.\n"
            "  head content  expected 0x%016llx  measured 0x%016llx\n"
            "  tail content  expected 0x%016llx  measured 0x%016llx\n"
            "  merkle hash   expected 0x%016llx  measured 0x%016llx\n"
            "  pool bytes    expected %llu  measured %llu\n"
            "Both builds agree with each other, so this is not hidden state: the format changed. "
            "If that change was deliberate, update these three constants in the same commit and "
            "say in the message what moved, because every federation cache entry keyed on the old "
            "value is now stale. If it was not deliberate, this is the DetSafe break §XIII says to "
            "stop for.\n",
            static_cast<unsigned long long>(kReferenceHeadContentHash),
            static_cast<unsigned long long>(first.head_content_hash),
            static_cast<unsigned long long>(kReferenceTailContentHash),
            static_cast<unsigned long long>(first.tail_content_hash),
            static_cast<unsigned long long>(kReferenceMerkleHash), static_cast<unsigned long long>(first.merkle_hash),
            static_cast<unsigned long long>(kReferencePoolBytes), static_cast<unsigned long long>(first.pool_bytes));
        return 7;
    }

    // The digest line of the outputs of the replay.  The runner of repetitions
    // compares it across runs, and the level leg across x86 levels.
    ::fixy::TestRunnerCtx const test{ctx};
    ::fixy::check::output_digest(test, ::fixy::TextView{"bit-exact replay of two chained regions"},
                                 ::fixy::check::OutputDigest{digest_of(first)});

    std::fprintf(stderr,
                 "OK: %u ops in two chained regions and %u slots reproduce across two arenas and two address "
                 "bases, and match the committed head content hash 0x%016llx, merkle hash 0x%016llx and pool "
                 "size %llu bytes\n",
                 kNumOps, kNumSlots, static_cast<unsigned long long>(first.head_content_hash),
                 static_cast<unsigned long long>(first.merkle_hash), static_cast<unsigned long long>(first.pool_bytes));
    return 0;
}
