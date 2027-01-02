// The content hash of a region folds the wiring of its ops, the metadata of
// their outputs, and their nesting depths.
//
// Two regions with the same ops and the same input metadata can still differ:
//   - Op 2 reads the output of op 0 and then the output of op 1, or the two in
//     the other order.  The source of each input tells them apart.
//   - Op 2 reads the first output of op 0 and then the second one, or the two in
//     the other order, as a program that swaps the results of std_mean.  The
//     port of each source tells them apart.
//   - Op 2 reads one external storage two times, or two external storages, as a
//     program that reads one buffer in place of another.  The number of each
//     storage tells them apart.
//   - Op 0 writes an output of 4 elements or of 8.  Op 1 reads a tensor of
//     its own, so no input of the region shows the difference.
//   - The post-order "op 0, op 1" is the list of "op 0 inside op 1" and of
//     "op 0, then op 1".  The depth of op 0 tells them apart.
// A region hash that misses one of these gives two different computations
// one key of the kernel cache.

#include <crucible/MerkleDag.h>
#include <crucible/TensorMeta.h>
#include <fixy/Core.h>

#include <cstdint>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Fixture.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using crucible::ContentHash;
using crucible::StorageSource;
using crucible::OpDepth;
using crucible::OpIndex;
using crucible::ExternalStorage;
using crucible::SchemaHash;
using crucible::SlotId;
using crucible::TensorMeta;
using crucible::TraceEntry;

[[nodiscard]] TensorMeta vector_meta(int64_t extent) {
    TensorMeta meta{};
    meta.set_shape(crucible::vector_tensor_shape(crucible::tensor_dim(extent)));
    meta.dtype = crucible::ScalarType::Float;
    return meta;
}

// The capabilities of the test: the arena of each region takes its alloc.
auto g_test = ::foundation::effects::testing::test();

// The output of an op of the region with the position port.
[[nodiscard]] StorageSource output_of(uint32_t op, uint16_t port = 0) {
    return StorageSource::of_output(OpIndex{op}, port);
}

// The external storage of the region with the number.
[[nodiscard]] StorageSource external(uint32_t number) { return StorageSource::of_external(ExternalStorage{number}); }

// One region of three ops: op 0 writes two outputs, op 1 writes one, and op 2
// reads the two sources first_read and second_read.  The output of op 1 is on
// the storage of written_b, and each other output is on a new one.  Each output
// has 4 elements, but the first one of op 0 has extent_a.  Each input of op 2 has the
// metadata of 4 elements and no slot, so only the sources tell its reads apart.
// One frame on the arena of the region builds the ops and their arrays, so the
// arrays of each op are in the arena of the op.
struct Region {
    ::fixy::BumpArena<crucible::DagArena> arena =
        ::fixy::mint_bump_arena<crucible::DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{4096});
    ::fixy::ArenaRun<TraceEntry const, crucible::DagArena> ops;

    Region(StorageSource first_read, StorageSource second_read, int64_t extent_a = 4, OpDepth depth_a = OpDepth{},
           StorageSource written_b = StorageSource{})
        : ops{build_ops_(arena, first_read, second_read, extent_a, depth_a, written_b)} {}

    Region(const Region&) = delete("the ops of a region point into its arrays");
    Region& operator=(const Region&) = delete("the ops of a region point into its arrays");

    [[nodiscard]] ContentHash hash() const { return crucible::compute_content_hash(ops.view()); }

private:
    [[nodiscard]] static ::fixy::ArenaRun<TraceEntry const, crucible::DagArena>
    build_ops_(::fixy::BumpArena<crucible::DagArena>& arena, StorageSource first_read, StorageSource second_read,
               int64_t extent_a, OpDepth depth_a, StorageSource written_b) {
        return ::foundation::core::with_arena_frame(arena, [first_read, second_read, extent_a, depth_a,
                                                            written_b](auto& frame) noexcept {
            const auto alloc = g_test.alloc;
            auto ops_run = crucible::make_op_run(alloc, frame, 3);
            const auto op_a = crucible::hold_op(ops_run, 0);
            op_a->schema_hash = SchemaHash{0xA};
            op_a->depth = depth_a;
            TraceEntry::set_outputs(frame, op_a,
                                    ::fixy::check::run_of(kTest, alloc, frame, vector_meta(extent_a), vector_meta(4)),
                                    ::fixy::check::run_of(kTest, alloc, frame, StorageSource{}, StorageSource{}),
                                    ::fixy::check::run_of(kTest, alloc, frame, SlotId{0}, SlotId{1}));
            const auto op_b = crucible::hold_op(ops_run, 1);
            op_b->schema_hash = SchemaHash{0xB};
            TraceEntry::set_outputs(frame, op_b, ::fixy::check::run_of(kTest, alloc, frame, vector_meta(4)),
                                    ::fixy::check::run_of(kTest, alloc, frame, written_b),
                                    ::fixy::check::run_of(kTest, alloc, frame, SlotId{2}));
            const auto op_c = crucible::hold_op(ops_run, 2);
            op_c->schema_hash = SchemaHash{0xC};
            TraceEntry::set_inputs(frame, op_c,
                                   ::fixy::check::run_of(kTest, alloc, frame, vector_meta(4), vector_meta(4)),
                                   ::fixy::check::run_of(kTest, alloc, frame, first_read, second_read),
                                   ::fixy::check::run_of(kTest, alloc, frame, SlotId{}, SlotId{}));
            const auto& built = ops_run;
            return built.weaken();
        });
    }
};

void test_swapped_wiring_hashes_apart() {
    const Region forward{output_of(0), output_of(1)};
    const Region again{output_of(0), output_of(1)};
    const Region swapped{output_of(1), output_of(0)};
    CRUCIBLE_TEST_ASSERT(kTest, forward.hash() == again.hash() && "one region hashes the same each time");
    CRUCIBLE_TEST_ASSERT(kTest, !(forward.hash() == swapped.hash())
                                    && "the producer of each input folds into the region hash");
    ::fixy::check::pass(kTest, "  test_swapped_wiring_hashes_apart: PASSED\n");
}

void test_swapped_outputs_hash_apart() {
    const Region forward{output_of(0, 0), output_of(0, 1)};
    const Region swapped{output_of(0, 1), output_of(0, 0)};
    CRUCIBLE_TEST_ASSERT(kTest,
                         !(forward.hash() == swapped.hash()) && "the port of each input folds into the region hash");
    ::fixy::check::pass(kTest, "  test_swapped_outputs_hash_apart: PASSED\n");
}

void test_external_storages_hash_apart() {
    const Region one_storage{external(0), external(0)};
    const Region two_storages{external(0), external(1)};
    const Region no_memory{external(0), StorageSource{}};
    const Region an_output{external(0), output_of(0)};
    CRUCIBLE_TEST_ASSERT(kTest, !(one_storage.hash() == two_storages.hash())
                                    && "the number of each external storage folds into the region hash");
    CRUCIBLE_TEST_ASSERT(kTest, !(one_storage.hash() == no_memory.hash()) && !(one_storage.hash() == an_output.hash())
                                    && !(no_memory.hash() == an_output.hash())
                                    && "the case of each source folds into the region hash");
    ::fixy::check::pass(kTest, "  test_external_storages_hash_apart: PASSED\n");
}

void test_output_sources_hash_apart() {
    const auto written_on = [](StorageSource written_b) noexcept {
        return Region{output_of(0), output_of(1), 4, OpDepth{}, written_b}.hash();
    };
    const ContentHash fresh = written_on(StorageSource{});
    const ContentHash first = written_on(output_of(0, 0));
    const ContentHash second = written_on(output_of(0, 1));
    CRUCIBLE_TEST_ASSERT(kTest, !(fresh == first) && !(fresh == second) && !(first == second)
                                    && "the storage of each output folds into the region hash");
    ::fixy::check::pass(kTest, "  test_output_sources_hash_apart: PASSED\n");
}

void test_output_metadata_hashes_apart() {
    const Region narrow{output_of(0), output_of(1), 4};
    const Region wide{output_of(0), output_of(1), 8};
    CRUCIBLE_TEST_ASSERT(kTest,
                         !(narrow.hash() == wide.hash()) && "the metadata of each output folds into the region hash");
    ::fixy::check::pass(kTest, "  test_output_metadata_hashes_apart: PASSED\n");
}

void test_nesting_hashes_apart() {
    const Region after{output_of(0), output_of(1), 4, OpDepth{}};
    const Region inside{output_of(0), output_of(1), 4, OpDepth{1}};
    CRUCIBLE_TEST_ASSERT(kTest, !(after.hash() == inside.hash()) && "the depth of each op folds into the region hash");
    ::fixy::check::pass(kTest, "  test_nesting_hashes_apart: PASSED\n");
}

}  // namespace

int main() {
    test_swapped_wiring_hashes_apart();
    test_swapped_outputs_hash_apart();
    test_external_storages_hash_apart();
    test_output_sources_hash_apart();
    test_output_metadata_hashes_apart();
    test_nesting_hashes_apart();
    ::fixy::check::pass(kTest, "test_region_hash_wiring: ALL PASSED\n");
    return 0;
}
