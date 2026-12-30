// The reason that a load gives for one fault in a fixed part of an image: of the region,
// of its plan and of an op.
//
// The image holds a region with a plan of one slot and one op with one scalar and no
// tensor.  Each case changes one field of a fixed part, so the image has one fault, and
// the load names the reason of that field.  A field that the content hash folds gives
// content_hash_mismatch, and a field that only the checksum covers gives
// checksum_mismatch.  A cut at each byte gives truncated.
//
// The cases name the fields by their offsets on disk and by no name of the code,
// so they hold the format and not the form of the reader.

#include <crucible/LoadError.h>
#include <crucible/MerkleDag.h>
#include <crucible/Serialize.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using ::crucible::DagArena;
using ::crucible::LoadError;
using Bytes = ::fixy::Quantity<::fixy::unit::Byte, std::size_t>;

constexpr std::uint64_t kSchema = 0xAB;

// The bytes of the fixed part of a region, of the one of its plan, and of one slot.
constexpr std::size_t kRegionBytes = 61;
constexpr std::size_t kPlanBytes = 36;
constexpr std::size_t kSlotBytes = 40;
// The plan stands after the fixed part of the region, and the op after the slot.
constexpr std::size_t kPlanAt = kRegionBytes;
constexpr std::size_t kOpAt = kPlanAt + kPlanBytes + kSlotBytes;

// The image of a region of one op with a plan of one slot.
[[nodiscard]] ::fixy::HeapArray<std::byte> make_image(::foundation::effects::Alloc alloc) {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{std::size_t{1} << 16});
    const crucible::DagRef<crucible::RegionNode const> region =
        ::foundation::core::with_arena_frame(arena, [alloc](auto& frame) noexcept {
            auto ops_run = crucible::make_op_run(alloc, frame, 1);
            const auto op = crucible::hold_op(ops_run, 0);
            op->schema_hash = crucible::SchemaHash{kSchema};
            op->shape_hash = crucible::ShapeHash{0x101};
            op->scope_hash = crucible::ScopeHash{0x202};
            op->callsite_hash = crucible::CallsiteHash{0x303};
            op->grad_enabled = true;
            crucible::TraceEntry::set_scalar_args(frame, op,
                                                  frame.template array<std::int64_t>(alloc, 1, std::int64_t{7}));
            const auto node = crucible::make_region(alloc, frame, ops_run);
            node->merkle_hash = crucible::MerkleHash{0x404};
            node->measured_ms = 1.5f;
            node->variant_id.advance(3);

            crucible::TensorSlot slot{};
            slot.slot_id = crucible::SlotId{0};
            slot.nbytes = 256;
            slot.birth_op = crucible::OpIndex{0};
            slot.death_op = crucible::OpIndex{0};
            const auto plan = frame.template make<crucible::MemoryPlan>(alloc);
            plan->pool_bytes = 256;
            frame.store(plan, &crucible::MemoryPlan::slots, frame.template array<crucible::TensorSlot>(alloc, 1, slot));
            frame.store(node, &crucible::RegionNode::plan, plan);
            return node.weaken();
        });
    auto [size, run] = ::fixy::with_mut(
        ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<std::byte>::constant<4096>(), std::byte{0}),
        [&region](auto lent) noexcept { return crucible::serialize_region(::fixy::to(*region), std::move(lent)); });
    CRUCIBLE_TEST_ASSERT(kTest, size > kOpAt);
    return ::fixy::mint_heap_array_copy<std::byte>(
        alloc, run.view().window(0, size).expect("the writer writes inside its image"));
}

// The reason that refuses the image, or none for an image that loads.
[[nodiscard]] ::fixy::Option<LoadError> fault_of(::foundation::effects::Alloc alloc,
                                                 ::fixy::View<const std::byte> image) {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{std::size_t{1} << 16});
    return crucible::deserialize_region(alloc, image, arena).err();
}

// Bytes of a fixed part with another value, from the offset at in the part, and the
// reason of the load.
struct Fault {
    ::fixy::TextView field{};
    std::size_t at = 0;
    std::uint8_t value = 0;
    LoadError reason = LoadError::truncated;
    std::size_t count = 1;
};

using enum LoadError;

constexpr ::fixy::FixedArray<Fault, 19> kRegionFaults{
    Fault{::fixy::TextView{"magic"}, 0, 0x00, bad_magic}, Fault{::fixy::TextView{"version"}, 4, 0x01, version_mismatch},
    Fault{::fixy::TextView{"kind of no node"}, 8, 0xFF, field_out_of_range},
    Fault{::fixy::TextView{"kind of a branch"}, 8, static_cast<std::uint8_t>(crucible::TraceNodeKind::BRANCH),
          wrong_kind},
    Fault{::fixy::TextView{"pad"}, 9, 0x01, field_out_of_range},
    Fault{::fixy::TextView{"merkle_hash"}, 16, 0xFF, checksum_mismatch},
    Fault{::fixy::TextView{"content_hash"}, 24, 0xFF, content_hash_mismatch, 8},
    // The slot of the plan lives at the op 0, which a region of no op does not have.
    Fault{::fixy::TextView{"num_ops of zero"}, 32, 0x00, slot_life_out_of_range},
    Fault{::fixy::TextView{"num_ops above the limit"}, 35, 0xFF, count_above_limit},
    Fault{::fixy::TextView{"first_op_schema"}, 36, 0xFF, first_schema_mismatch},
    Fault{::fixy::TextView{"numerics"}, 44, 0x01, content_hash_mismatch},
    Fault{::fixy::TextView{"numerics of the sentinel"}, 44, 0xFF, content_hash_mismatch, 8},
    Fault{::fixy::TextView{"measured_ms"}, 52, 0x01, checksum_mismatch},
    Fault{::fixy::TextView{"measured_ms below zero"}, 55, 0xBF, field_out_of_range},
    Fault{::fixy::TextView{"measured_ms of no number"}, 52, 0xFF, field_out_of_range, 4},
    Fault{::fixy::TextView{"variant_id"}, 56, 0x04, checksum_mismatch},
    Fault{::fixy::TextView{"variant_id of the largest value"}, 56, 0xFF, checksum_mismatch, 4},
    // The load then reads the bytes of the plan as an op.
    Fault{::fixy::TextView{"has_plan of zero"}, 60, 0x00, field_out_of_range},
    Fault{::fixy::TextView{"has_plan"}, 60, 0x02, field_out_of_range}};

constexpr ::fixy::FixedArray<Fault, 14> kPlanFaults{
    Fault{::fixy::TextView{"pool_bytes above the limit"}, 7, 0xFF, plan_unservable},
    Fault{::fixy::TextView{"pool_bytes below the slot"}, 1, 0x00, plan_unservable},
    Fault{::fixy::TextView{"pool_bytes"}, 1, 0x02, checksum_mismatch},
    Fault{::fixy::TextView{"num_slots above the limit"}, 11, 0xFF, count_above_limit},
    Fault{::fixy::TextView{"num_slots past the image"}, 9, 0x01, truncated},
    Fault{::fixy::TextView{"num_external"}, 12, 0x01, plan_unservable},
    Fault{::fixy::TextView{"device_type of no device"}, 16, 0xFF, field_out_of_range},
    Fault{::fixy::TextView{"device_type"}, 16, 0x01, checksum_mismatch},
    Fault{::fixy::TextView{"device_idx"}, 17, 0x03, checksum_mismatch},
    Fault{::fixy::TextView{"first byte of the pad"}, 18, 0x01, field_out_of_range},
    Fault{::fixy::TextView{"last byte of the pad"}, 19, 0x01, field_out_of_range},
    Fault{::fixy::TextView{"device_capability"}, 20, 0xFF, checksum_mismatch, 8},
    Fault{::fixy::TextView{"rank"}, 28, 0x05, checksum_mismatch},
    Fault{::fixy::TextView{"world_size"}, 32, 0x05, checksum_mismatch}};

constexpr ::fixy::FixedArray<Fault, 17> kOpFaults{
    Fault{::fixy::TextView{"schema_hash of zero"}, 0, 0x00, field_out_of_range},
    Fault{::fixy::TextView{"schema_hash"}, 0, 0xAC, content_hash_mismatch},
    Fault{::fixy::TextView{"shape_hash"}, 8, 0xFF, content_hash_mismatch},
    Fault{::fixy::TextView{"scope_hash"}, 16, 0xFF, checksum_mismatch},
    Fault{::fixy::TextView{"callsite_hash"}, 24, 0xFF, checksum_mismatch},
    Fault{::fixy::TextView{"num_inputs"}, 33, 0xFF, count_above_limit},
    Fault{::fixy::TextView{"num_outputs"}, 35, 0xFF, count_above_limit},
    Fault{::fixy::TextView{"num_scalar_args"}, 36, 0x06, count_above_limit},
    Fault{::fixy::TextView{"grad_enabled"}, 38, 0x02, field_out_of_range},
    Fault{::fixy::TextView{"flags with the gradient mode"}, 39, 0x20, field_out_of_range},
    Fault{::fixy::TextView{"flags with the tag of slot 4"}, 39, 0x40, field_out_of_range},
    Fault{::fixy::TextView{"flags of another phase"}, 39, 0x04, checksum_mismatch},
    Fault{::fixy::TextView{"kernel_id of no kernel"}, 40, 0xFF, field_out_of_range},
    Fault{::fixy::TextView{"kernel_id"}, 40, 0x01, checksum_mismatch},
    Fault{::fixy::TextView{"depth"}, 41, 0x01, content_hash_mismatch},
    Fault{::fixy::TextView{"scalar_kinds with the top bit"}, 44, 0x80, field_out_of_range},
    Fault{::fixy::TextView{"scalar_kinds of a slot past the count"}, 43, 0x04, field_out_of_range}};

// Loads the image with each fault of the part that starts at part_at.
void check_faults(::foundation::effects::Alloc alloc, ::fixy::View<const std::byte> image, ::fixy::TextView part,
                  std::size_t part_at, ::fixy::View<Fault const> faults) {
    std::uint32_t wrong = 0;
    for (Fault const& fault : faults) {
        ::fixy::HeapArray<std::byte> damaged = ::fixy::mint_heap_array_copy<std::byte>(alloc, image);
        for (std::size_t byte = 0; byte < fault.count; ++byte)
            damaged.set(part_at + fault.at + byte, std::byte{fault.value});
        const ::fixy::Option<LoadError> found = fault_of(alloc, damaged.view());
        if (found == ::fixy::some(fault.reason)) continue;
        ++wrong;
        if (found.is_none()) ::fixy::report(::fixy::Sink::Err, "  a fault in {} of the {} loads\n", fault.field, part);
        for (LoadError const reason : found) {
            ::fixy::report(::fixy::Sink::Err, "  a fault in {} of the {} gives the reason {} and not {}\n", fault.field,
                           part, std::to_underlying(reason), std::to_underlying(fault.reason));
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, wrong == 0);
    ::fixy::check::pass(kTest, "  one fault of each field of the {}: PASSED\n", part);
}

void test_a_cut_at_each_byte(::foundation::effects::Alloc alloc, ::fixy::View<const std::byte> image) {
    for (std::size_t kept = 0; kept < image.size(); ++kept) {
        const ::fixy::View<const std::byte> cut = image.window(0, kept).expect("the cut is inside the image");
        CRUCIBLE_TEST_ASSERT(kTest, fault_of(alloc, cut) == ::fixy::some(LoadError::truncated));
    }
    ::fixy::check::pass(kTest, "  a cut at each byte: PASSED\n");
}

}  // namespace

int main() {
    const ::foundation::effects::Alloc alloc = ::foundation::effects::testing::test().alloc;
    const ::fixy::HeapArray<std::byte> image = make_image(alloc);
    CRUCIBLE_TEST_ASSERT(kTest, fault_of(alloc, image.view()).is_none() && "the image with no fault loads");
    CRUCIBLE_TEST_ASSERT(kTest, *image.view().get(kOpAt).expect("the op is in the image") == std::byte{kSchema}
                                    && "the op stands at its place");
    check_faults(alloc, image.view(), ::fixy::TextView{"region"}, 0, kRegionFaults.view());
    check_faults(alloc, image.view(), ::fixy::TextView{"plan"}, kPlanAt, kPlanFaults.view());
    check_faults(alloc, image.view(), ::fixy::TextView{"op"}, kOpAt, kOpFaults.view());
    test_a_cut_at_each_byte(alloc, image.view());
    ::fixy::check::pass(kTest, "test_serialize_op_faults: all tests passed\n");
    return 0;
}
