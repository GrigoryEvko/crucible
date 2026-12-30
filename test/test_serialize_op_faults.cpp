// The reason that a load gives for one fault in the fixed part of an op.
//
// The image holds one op with one scalar and no tensor.  Each case changes one
// byte of one field of the fixed part, so the image has one fault, and the load
// names the reason of that field.  A field that the content hash folds gives
// content_hash_mismatch, and a field that only the checksum covers gives
// checksum_mismatch.  A cut at each byte of the fixed part gives truncated.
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

// The op stands after the header, the fields of the region and the plan flag.
constexpr std::size_t kOpAt = 61;
// The bytes of the fixed part of an op.
constexpr std::size_t kOpBytes = 45;

// The image of a region of one op.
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
            return crucible::make_region(alloc, frame, ops_run).weaken();
        });
    auto [size, run] = ::fixy::with_mut(
        ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<std::byte>::constant<4096>(), std::byte{0}),
        [&region](auto lent) noexcept { return crucible::serialize_region(::fixy::to(*region), std::move(lent)); });
    CRUCIBLE_TEST_ASSERT(kTest, size > kOpAt + kOpBytes);
    return ::fixy::mint_heap_array_copy<std::byte>(
        alloc, run.view().window(0, size).expect("the writer writes inside its image"));
}

// The reason that refuses the image, or none for an image that loads.
[[nodiscard]] ::fixy::Option<LoadError> fault_of(::foundation::effects::Alloc alloc,
                                                 ::fixy::View<const std::byte> image) {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{std::size_t{1} << 16});
    return crucible::deserialize_region(alloc, image, arena).err();
}

// One byte of the fixed part with another value, and the reason of the load.
struct Fault {
    ::fixy::TextView field{};
    std::size_t at = 0;
    std::uint8_t value = 0;
    LoadError reason = LoadError::truncated;
};

void test_one_fault_of_each_field(::foundation::effects::Alloc alloc, ::fixy::View<const std::byte> image) {
    using enum LoadError;
    constexpr ::fixy::FixedArray<Fault, 17> kFaults{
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
    for (Fault const& fault : kFaults) {
        ::fixy::HeapArray<std::byte> damaged = ::fixy::mint_heap_array_copy<std::byte>(alloc, image);
        damaged.set(kOpAt + fault.at, std::byte{fault.value});
        const ::fixy::Option<LoadError> found = fault_of(alloc, damaged.view());
        for (LoadError const reason : found) {
            if (reason == fault.reason) continue;
            ::fixy::report(::fixy::Sink::Err, "  a fault in {} gives the reason {} and not {}\n", fault.field,
                           std::to_underlying(reason), std::to_underlying(fault.reason));
        }
        CRUCIBLE_TEST_ASSERT(kTest, found == ::fixy::some(fault.reason));
    }
    ::fixy::check::pass(kTest, "  one fault of each field: PASSED\n");
}

void test_a_cut_in_the_fixed_part(::foundation::effects::Alloc alloc, ::fixy::View<const std::byte> image) {
    for (std::size_t kept = 0; kept < kOpBytes; ++kept) {
        const ::fixy::View<const std::byte> cut = image.window(0, kOpAt + kept).expect("the cut is inside the image");
        CRUCIBLE_TEST_ASSERT(kTest, fault_of(alloc, cut) == ::fixy::some(LoadError::truncated));
    }
    ::fixy::check::pass(kTest, "  a cut in the fixed part: PASSED\n");
}

}  // namespace

int main() {
    const ::foundation::effects::Alloc alloc = ::foundation::effects::testing::test().alloc;
    const ::fixy::HeapArray<std::byte> image = make_image(alloc);
    CRUCIBLE_TEST_ASSERT(kTest, fault_of(alloc, image.view()).is_none() && "the image with no fault loads");
    CRUCIBLE_TEST_ASSERT(kTest, *image.view().get(kOpAt).expect("the op is in the image") == std::byte{kSchema}
                                    && "the op stands at its place");
    test_one_fault_of_each_field(alloc, image.view());
    test_a_cut_in_the_fixed_part(alloc, image.view());
    ::fixy::check::pass(kTest, "test_serialize_op_faults: all tests passed\n");
    return 0;
}
