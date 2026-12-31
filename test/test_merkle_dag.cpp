#include "test_kernels.h"

#include <crucible/KernelCache.h>
#include <crucible/MerkleDag.h>
#include <fixy/concurrent/HandleTraits.h>
#include <foundation/Linear.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Fixture.h>
#include <foundation/effects/Effect.h>
#include <fixy/Core.h>

#include <limits>
#include <type_traits>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using crucible::SchemaHash;
using crucible::ContentHash;
using crucible::MerkleHash;
using crucible::test::is_found;
using crucible::test::make_kernel;

namespace {

// The content hash of a region of the one op at position of the ops, under no
// recipe.
[[nodiscard]] crucible::ContentHash hash_one_op(::fixy::View<const crucible::TraceEntry> ops,
                                                std::size_t position) noexcept {
    return crucible::compute_content_hash(ops.window(position, 1).expect("the ops hold the op at the position"));
}

// Two ops of the two schema hashes and no arrays, which one frame on the arena
// builds.  An op does not copy, so a test builds its ops in an arena.  The ops
// live as long as the arena.
[[nodiscard]] ::fixy::ArenaRun<crucible::TraceEntry const, crucible::DagArena>
two_ops(::fixy::BumpArena<crucible::DagArena>& arena, SchemaHash first, SchemaHash second) noexcept {
    return ::foundation::core::with_arena_frame(arena, [first, second](auto& frame) noexcept {
        auto ops_run = crucible::make_op_run(::foundation::effects::testing::test().alloc, frame, 2);
        crucible::hold_op(ops_run, 0)->schema_hash = first;
        crucible::hold_op(ops_run, 1)->schema_hash = second;
        const auto& built = ops_run;
        return built.weaken();
    });
}

}  // namespace

[[gnu::cold]] int main() {
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<crucible::DagArena> arena = ::fixy::mint_bump_arena<crucible::DagArena>(
        ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 16});
    crucible::test::Kernels kernels = crucible::test::make_kernel_arena();

    const ::fixy::FixedArray<crucible::TensorDim, 2> dims{::crucible::tensor_dim(32), ::crucible::tensor_dim(64)};
    crucible::TensorMeta m{};
    m.set_shape(
        crucible::contiguous_tensor_shape(crucible::TensorSizes{dims.view()}).expect("a contiguous shape of rank 2"));
    m.dtype = crucible::ScalarType::Float;
    auto nbytes = crucible::compute_storage_nbytes(crucible::external_tensor_meta(m));
    auto nbytes_det = crucible::compute_storage_nbytes_det(crucible::external_tensor_meta(m));
    static_assert(std::is_same_v<decltype(nbytes_det),
                                 ::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, ::fixy::Saturated<uint64_t>>>);
    CRUCIBLE_TEST_ASSERT(kTest, nbytes_det.peek() == nbytes);
    // (31*64 + 63*1 + 1) * 4 = 2048 * 4 = 8192 (= 32 * 64 * sizeof(float))
    CRUCIBLE_TEST_ASSERT(kTest, nbytes.value() == 8192);
    CRUCIBLE_TEST_ASSERT(kTest, !nbytes.was_clamped() && "well-formed tensor must not saturate");

    {
        // 2^32 × 2^32 = 2^64, which overflows int64_t.
        const ::fixy::FixedArray<crucible::TensorDim, 2> huge_lanes{::crucible::tensor_dim(1LL << 32),
                                                                    ::crucible::tensor_dim(1)};
        crucible::TensorMeta huge{};
        huge.set_shape(crucible::mint_tensor_shape(crucible::TensorSizes{huge_lanes.view()},
                                                   crucible::TensorStrides{huge_lanes.view()})
                           .expect("a shape of rank 2"));
        huge.dtype = crucible::ScalarType::Float;
        auto nb = crucible::compute_storage_nbytes(crucible::external_tensor_meta(huge));
        CRUCIBLE_TEST_ASSERT(kTest, nb.value() == UINT64_MAX && "huge tensor must saturate value to UINT64_MAX");
        CRUCIBLE_TEST_ASSERT(kTest, nb.was_clamped() && "huge tensor must carry clamped=true");
    }

    // The public name and the vector routine are one algorithm.
    //
    // This assertion could not say anything before: compute_storage_nbytes
    // was a separate transcription of the same steps in MerkleDag.h, so
    // comparing it against the vector routine compared two independent
    // copies that happened to agree, and the differential fuzzer next door
    // was pinning the two copies production did not use. The public name
    // forwards to the scalar reference now, which is the routine the fuzzer
    // holds the vector one against.
    //
    // The shapes below are the ones the two paths diverge on first: a
    // negative stride, which drives the min/max accumulators apart, a zero
    // extent, which returns before the vector path's screen, and a scalar,
    // which returns before either loop.
    {
        auto agrees = [](const crucible::TensorMeta& meta) {
            return crucible::compute_storage_nbytes(crucible::external_tensor_meta(meta))
                == crucible::detail::compute_storage_nbytes_simd(crucible::external_tensor_meta(meta));
        };

        const ::fixy::FixedArray<crucible::TensorDim, 2> reversed_strides{::crucible::tensor_dim(-4),
                                                                          ::crucible::tensor_dim(1)};
        const ::fixy::FixedArray<crucible::TensorDim, 2> reversed_sizes{::crucible::tensor_dim(8),
                                                                        ::crucible::tensor_dim(4)};
        crucible::TensorMeta reversed{};
        reversed.set_shape(crucible::mint_tensor_shape(crucible::TensorSizes{reversed_sizes.view()},
                                                       crucible::TensorStrides{reversed_strides.view()})
                               .expect("a shape of rank 2"));
        reversed.dtype = crucible::ScalarType::Double;
        CRUCIBLE_TEST_ASSERT(kTest, agrees(reversed)
                                        && "the public storage-span name stopped forwarding to the tested reference");

        const ::fixy::FixedArray<crucible::TensorDim, 2> empty_sizes{::crucible::tensor_dim(8),
                                                                     ::crucible::tensor_dim(0)};
        crucible::TensorMeta empty_extent = reversed;
        empty_extent.set_shape(crucible::mint_tensor_shape(crucible::TensorSizes{empty_sizes.view()},
                                                           crucible::TensorStrides{reversed_strides.view()})
                                   .expect("a shape of rank 2"));
        CRUCIBLE_TEST_ASSERT(kTest, agrees(empty_extent));

        crucible::TensorMeta scalar_meta{};
        scalar_meta.dtype = crucible::ScalarType::ComplexDouble;
        CRUCIBLE_TEST_ASSERT(kTest, agrees(scalar_meta));

        CRUCIBLE_TEST_ASSERT(kTest, agrees(m));
    }

    ::foundation::core::with_arena_frame(arena, [alloc = test.alloc](auto& frame) noexcept {
        auto ops_run = crucible::make_op_run(alloc, frame, 3);
        // A plain View of an arena run: the View carries no brand of its arena.
        ::fixy::View<crucible::TraceEntry> const ops = ops_run.view();
        ops.get(0).expect("the run holds three ops")->schema_hash = SchemaHash{0xAABB};
        ops.get(1).expect("the run holds three ops")->schema_hash = SchemaHash{0xCCDD};
        ops.get(2).expect("the run holds three ops")->schema_hash = SchemaHash{0xEEFF};
        // The nodes are held as references, and only a node of a store
        // keeps its FrameRef: a Ref local in this large function costs the
        // Debug compile far more than a reference.
        auto const region_node = crucible::make_region(alloc, frame, ops_run);
        crucible::RegionNode& region = *region_node;
        CRUCIBLE_TEST_ASSERT(kTest, region.kind == crucible::TraceNodeKind::REGION);
        CRUCIBLE_TEST_ASSERT(kTest, region.num_ops() == 3);
        CRUCIBLE_TEST_ASSERT(kTest, region.op_at(0).schema_hash == SchemaHash{0xAABB});
        CRUCIBLE_TEST_ASSERT(kTest, region.op_at(2).schema_hash == SchemaHash{0xEEFF});
        CRUCIBLE_TEST_ASSERT(kTest, region.first_op_schema == SchemaHash{0xAABB});
        CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(region.content_hash));

        ContentHash h1 = region.content_hash;
        const crucible::RegionNode& region2 = *crucible::make_region(alloc, frame, ops_run);
        CRUCIBLE_TEST_ASSERT(kTest, region2.content_hash == h1);

        auto const terminal_node = crucible::make_terminal(alloc, frame);
        crucible::TraceNode& terminal = *terminal_node;
        CRUCIBLE_TEST_ASSERT(kTest, terminal.kind == crucible::TraceNodeKind::TERMINAL);
        CRUCIBLE_TEST_ASSERT(kTest, terminal.next.is_none());

        frame.store(region_node, &crucible::TraceNode::next, terminal_node);
        crucible::recompute_merkle(region);
        CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(region.merkle_hash));
    });

    // RowHash{0} is the row identity of a bare, unwrapped type, so it is
    // the row every untyped call site keys on.
    crucible::KernelCache cache{test.alloc};
    using crucible::RowHash;
    using KernelSlot = crucible::KernelCache::KernelCacheSlot;
    using SlotSnapshot = crucible::KernelCache::KernelCacheSlotSnapshot;
    static_assert(sizeof(KernelSlot) == 24);
    static_assert(alignof(KernelSlot) == 8);
    static_assert(sizeof(SlotSnapshot) == 24);
    static_assert(::foundation::linear::is_marked_linear(^^KernelSlot::WriterHandle),
                  "the writer handle is the one writer of its slot, and publish() is its door");
    static_assert(::fixy::concurrent::IsSwmrReader<KernelSlot::ReaderHandle>);
    static_assert(std::is_same_v<::fixy::concurrent::swmr_reader_value_t<KernelSlot::ReaderHandle>, SlotSnapshot>);

    CRUCIBLE_FATAL_INVARIANT(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash{0}).is_none());
    auto const first = make_kernel(kernels);
    CRUCIBLE_FATAL_INVARIANT(
        cache.insert(test.alloc, test.nondet, ContentHash{0x1234}, RowHash{0}, first.another()).is_ok());
    CRUCIBLE_FATAL_INVARIANT(is_found(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash{0}), first));
    auto const second = make_kernel(kernels);
    CRUCIBLE_FATAL_INVARIANT(
        cache.insert(test.alloc, test.nondet, ContentHash{0x1234}, RowHash{0}, second.another()).is_ok());
    CRUCIBLE_FATAL_INVARIANT(is_found(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash{0}), second));

    auto const of_row = make_kernel(kernels);
    CRUCIBLE_FATAL_INVARIANT(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash{0xAA}).is_none());
    CRUCIBLE_FATAL_INVARIANT(
        cache.insert(test.alloc, test.nondet, ContentHash{0x1234}, RowHash{0xAA}, of_row.another()).is_ok());
    CRUCIBLE_FATAL_INVARIANT(is_found(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash{0xAA}), of_row));
    CRUCIBLE_FATAL_INVARIANT(is_found(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash{0}), second));
    CRUCIBLE_FATAL_INVARIANT(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash{0xBB}).is_none());

    // The probe distinguishes a variant update from a sibling row: an
    // insert under an occupied (content, row) replaces that slot alone.
    auto const of_row_again = make_kernel(kernels);
    CRUCIBLE_FATAL_INVARIANT(
        cache.insert(test.alloc, test.nondet, ContentHash{0x1234}, RowHash{0xAA}, of_row_again.another()).is_ok());
    CRUCIBLE_FATAL_INVARIANT(is_found(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash{0xAA}), of_row_again));
    CRUCIBLE_FATAL_INVARIANT(is_found(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash{0}), second));

    // Row discrimination is not bound to one content_hash slot index.
    auto const of_other_content = make_kernel(kernels);
    CRUCIBLE_FATAL_INVARIANT(
        cache.insert(test.alloc, test.nondet, ContentHash{0x9999}, RowHash{0xAA}, of_other_content.another()).is_ok());
    CRUCIBLE_FATAL_INVARIANT(is_found(cache.lookup(test.nondet, ContentHash{0x9999}, RowHash{0xAA}), of_other_content));
    CRUCIBLE_FATAL_INVARIANT(cache.lookup(test.nondet, ContentHash{0x9999}, RowHash{0}).is_none());
    CRUCIBLE_FATAL_INVARIANT(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash{0xCC}).is_none());

    // The sentinel row is reserved for end-of-region markers elsewhere.
    // The cache must treat it as an ordinary 64-bit row identity.
    auto const of_sentinel_row = make_kernel(kernels);
    CRUCIBLE_FATAL_INVARIANT(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash::sentinel()).is_none());
    CRUCIBLE_FATAL_INVARIANT(
        cache.insert(test.alloc, test.nondet, ContentHash{0x1234}, RowHash::sentinel(), of_sentinel_row.another())
            .is_ok());
    CRUCIBLE_FATAL_INVARIANT(
        is_found(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash::sentinel()), of_sentinel_row));
    CRUCIBLE_FATAL_INVARIANT(is_found(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash{0}), second));
    CRUCIBLE_FATAL_INVARIANT(is_found(cache.lookup(test.nondet, ContentHash{0x1234}, RowHash{0xAA}), of_row_again));

    // Many rows under one content_hash drive the probe chain around
    // the table.
    {
        crucible::KernelCache row_pressure_cache(test.alloc, /*capacity=*/16);
        constexpr uint32_t N = 8;  // half the table — leaves room for probes
        ::fixy::FixedList<crucible::KernelShare, N> row_kernels{};
        for (uint32_t i = 0; i < N; ++i) {
            auto kernel = make_kernel(kernels);
            CRUCIBLE_FATAL_INVARIANT(row_pressure_cache
                                         .insert(test.alloc, test.nondet, ContentHash{0xABCDEF},  // one shared content
                                                 RowHash{0x100 + i},  // distinct rows
                                                 kernel.another())
                                         .is_ok());
            CRUCIBLE_FATAL_INVARIANT(row_kernels.append(std::move(kernel)).is_ok());
        }
        for (uint32_t i = 0; i < N; ++i) {
            CRUCIBLE_FATAL_INVARIANT(
                is_found(row_pressure_cache.lookup(test.nondet, ContentHash{0xABCDEF}, RowHash{0x100 + i}),
                         *row_kernels.view().get(i).expect("the list holds each kernel")));
        }
        // The probe terminates on an absent row instead of matching a
        // foreign-row sibling that shares the content hash.
        CRUCIBLE_FATAL_INVARIANT(
            row_pressure_cache.lookup(test.nondet, ContentHash{0xABCDEF}, RowHash{0xDEAD}).is_none());
    }

    {
        crucible::KernelCache tiny_cache(test.alloc, /*capacity=*/4);
        for (uint32_t i = 0; i < 4; ++i) {
            CRUCIBLE_FATAL_INVARIANT(
                tiny_cache.insert(test.alloc, test.nondet, ContentHash{0x42}, RowHash{0xA00 + i}, make_kernel(kernels))
                    .is_ok());
        }
        // The fifth insert finds no empty slot: all four hold the same
        // content under a different row, so none is a variant update.
        auto fifth = tiny_cache.insert(test.alloc, test.nondet, ContentHash{0x42}, RowHash{0xA04},  // novel row
                                       make_kernel(kernels));
        CRUCIBLE_TEST_ASSERT(kTest, std::move(fifth).err().match(
                                        [](crucible::KernelCache::InsertError error) noexcept {
                                            return error == crucible::KernelCache::InsertError::TableFull;
                                        },
                                        []() noexcept { return false; }));
        // A full table still accepts a variant update.  TableFull is
        // returned only when no (content, row) match exists.
        auto const replacement = make_kernel(kernels);
        auto variant = tiny_cache.insert(test.alloc, test.nondet, ContentHash{0x42}, RowHash{0xA00},  // existing row
                                         replacement.another());
        CRUCIBLE_TEST_ASSERT(kTest, variant.is_ok());
        CRUCIBLE_FATAL_INVARIANT(
            is_found(tiny_cache.lookup(test.nondet, ContentHash{0x42}, RowHash{0xA00}), replacement));
    }

    // RowHash{0} is a lookup target like any other row.  This sequence
    // is the single-threaded stand-in for a concurrent hazard: an
    // inserter that observes a claimed-but-unpublished slot for content
    // C must not mistake it for the (C, 0) slot and silently lose the
    // pending kernel.  Inserting under row 0, then a second row, then
    // row 0 again reproduces the same slot observation the race makes.
    {
        crucible::KernelCache audit2_cache(test.alloc, /*capacity=*/16);
        auto const row_0_first = make_kernel(kernels);
        auto const other_row = make_kernel(kernels);
        auto const row_0_second = make_kernel(kernels);

        CRUCIBLE_FATAL_INVARIANT(
            audit2_cache.insert(test.alloc, test.nondet, ContentHash{0x55AA}, RowHash{0}, row_0_first.another())
                .is_ok());

        CRUCIBLE_FATAL_INVARIANT(
            audit2_cache.insert(test.alloc, test.nondet, ContentHash{0x55AA}, RowHash{0xBEEF}, other_row.another())
                .is_ok());

        CRUCIBLE_FATAL_INVARIANT(
            is_found(audit2_cache.lookup(test.nondet, ContentHash{0x55AA}, RowHash{0}), row_0_first));
        CRUCIBLE_FATAL_INVARIANT(
            is_found(audit2_cache.lookup(test.nondet, ContentHash{0x55AA}, RowHash{0xBEEF}), other_row));

        CRUCIBLE_FATAL_INVARIANT(
            audit2_cache.insert(test.alloc, test.nondet, ContentHash{0x55AA}, RowHash{0}, row_0_second.another())
                .is_ok());

        CRUCIBLE_FATAL_INVARIANT(
            is_found(audit2_cache.lookup(test.nondet, ContentHash{0x55AA}, RowHash{0}), row_0_second));
        CRUCIBLE_FATAL_INVARIANT(
            is_found(audit2_cache.lookup(test.nondet, ContentHash{0x55AA}, RowHash{0xBEEF}), other_row));
    }

    CRUCIBLE_TEST_ASSERT(kTest, crucible::element_size(crucible::ScalarType::Float) == crucible::ElementBytes{4});
    CRUCIBLE_TEST_ASSERT(kTest, crucible::element_size(crucible::ScalarType::Double) == crucible::ElementBytes{8});
    CRUCIBLE_TEST_ASSERT(kTest, crucible::element_size(crucible::ScalarType::Half) == crucible::ElementBytes{2});
    CRUCIBLE_TEST_ASSERT(kTest, crucible::element_size(crucible::ScalarType::Byte) == crucible::ElementBytes{1});
    CRUCIBLE_TEST_ASSERT(kTest,
                         crucible::element_size(crucible::ScalarType::ComplexDouble) == crucible::ElementBytes{16});

    // Two regions with byte-identical ops but different numerical
    // recipes must produce distinct content hashes.  Otherwise a kernel
    // compiled under one recipe serves lookups made under another, and
    // replay stops being deterministic.
    {
        // A fold takes the hash of a recipe from compute_recipe_hash, which
        // is never zero and never the marker.  hashed() fills the hash field
        // with the same value.
        constexpr crucible::NumericalRecipe recipe_tc = crucible::hashed(crucible::NumericalRecipe{
            .accum_dtype = crucible::ScalarType::Float,
            .out_dtype = crucible::ScalarType::Half,
            .reduction_algo = crucible::ReductionAlgo::PAIRWISE,
            .rounding = ::foundation::core::RoundingMode::RN,
            .scale_policy = crucible::ScalePolicy::NONE,
            .softmax = crucible::SoftmaxRecurrence::ONLINE_LSE,
            .determinism = crucible::ReductionDeterminism::BITEXACT_TC,
            .flags = {},
            .hash = {},
        });
        constexpr crucible::NumericalRecipe recipe_strict = crucible::hashed(crucible::NumericalRecipe{
            .accum_dtype = crucible::ScalarType::Float,
            .out_dtype = crucible::ScalarType::Float,
            .reduction_algo = crucible::ReductionAlgo::PAIRWISE,
            .rounding = ::foundation::core::RoundingMode::RN,
            .scale_policy = crucible::ScalePolicy::NONE,
            .softmax = crucible::SoftmaxRecurrence::ONLINE_LSE,
            .determinism = crucible::ReductionDeterminism::BITEXACT_STRICT,
            .flags = {},
            .hash = {},
        });
        CRUCIBLE_TEST_ASSERT(kTest, recipe_tc.hash != recipe_strict.hash);
        CRUCIBLE_TEST_ASSERT(kTest, recipe_tc.hash.raw() != 0);
        CRUCIBLE_TEST_ASSERT(kTest, !recipe_tc.hash.is_sentinel());
        CRUCIBLE_TEST_ASSERT(kTest, recipe_strict.hash.raw() != 0);
        CRUCIBLE_TEST_ASSERT(kTest, !recipe_strict.hash.is_sentinel());
        const crucible::FoldableRecipeHash key_tc = crucible::compute_recipe_hash(recipe_tc);
        const crucible::FoldableRecipeHash key_strict = crucible::compute_recipe_hash(recipe_strict);
        CRUCIBLE_TEST_ASSERT(kTest, key_tc.value() == recipe_tc.hash);
        CRUCIBLE_TEST_ASSERT(kTest, key_strict.value() == recipe_strict.hash);

        const auto recipe_ops = two_ops(arena, SchemaHash{0xDEAD}, SchemaHash{0xBEEF});
        const ::fixy::View<const crucible::TraceEntry> ops_span = recipe_ops.view();

        const ContentHash h_null = crucible::compute_content_hash(ops_span);

        const ContentHash h_tc = crucible::compute_content_hash(ops_span, key_tc);
        const ContentHash h_strict = crucible::compute_content_hash(ops_span, key_strict);
        CRUCIBLE_TEST_ASSERT(kTest, h_tc != h_strict);
        CRUCIBLE_TEST_ASSERT(kTest, h_tc != h_null);
        CRUCIBLE_TEST_ASSERT(kTest, h_strict != h_null);

        const ContentHash h_tc_again = crucible::compute_content_hash(ops_span, key_tc);
        CRUCIBLE_TEST_ASSERT(kTest, h_tc == h_tc_again);

        // The recipe contribution is additive: ops still disambiguate
        // under a fixed recipe.
        const auto alt_recipe_ops = two_ops(arena, SchemaHash{0xFACE}, SchemaHash{0xBEEF});
        const ::fixy::View<const crucible::TraceEntry> alt_ops_span = alt_recipe_ops.view();
        const ContentHash h_alt_tc = crucible::compute_content_hash(alt_ops_span, key_tc);
        CRUCIBLE_TEST_ASSERT(kTest, h_alt_tc != h_tc);

        ::foundation::core::with_arena_frame(arena, [&test, &kernels, key_tc, key_strict](auto& frame) noexcept {
            auto rops_a_run = crucible::make_op_run(test.alloc, frame, 2);
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<crucible::TraceEntry> const rops_a = rops_a_run.view();
            rops_a.get(0).expect("the run holds two ops")->schema_hash = SchemaHash{0x0A0A};
            rops_a.get(1).expect("the run holds two ops")->schema_hash = SchemaHash{0x0B0B};
            auto rops_b_run = crucible::make_op_run(test.alloc, frame, 2);
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<crucible::TraceEntry> const rops_b = rops_b_run.view();
            rops_b.get(0).expect("the run holds two ops")->schema_hash = SchemaHash{0x0A0A};
            rops_b.get(1).expect("the run holds two ops")->schema_hash = SchemaHash{0x0B0B};

            const crucible::RegionNode& r_tc = *crucible::make_region(test.alloc, frame, rops_a_run, key_tc);
            const crucible::RegionNode& r_strict = *crucible::make_region(test.alloc, frame, rops_b_run, key_strict);
            const crucible::RegionNode& r_none = *crucible::make_region(test.alloc, frame, rops_a_run);

            CRUCIBLE_TEST_ASSERT(kTest, r_tc.content_hash != r_strict.content_hash);
            CRUCIBLE_TEST_ASSERT(kTest, r_tc.content_hash != r_none.content_hash);
            CRUCIBLE_TEST_ASSERT(kTest, r_strict.content_hash != r_none.content_hash);

            const ContentHash direct_tc = crucible::compute_content_hash(rops_a, key_tc);
            CRUCIBLE_TEST_ASSERT(kTest, r_tc.content_hash == direct_tc);

            crucible::KernelCache rcache{test.alloc};
            auto const tc_kernel = make_kernel(kernels);
            using crucible::RowHash;
            CRUCIBLE_FATAL_INVARIANT(
                rcache.insert(test.alloc, test.nondet, r_tc.content_hash, RowHash{0}, tc_kernel.another()).is_ok());
            CRUCIBLE_FATAL_INVARIANT(is_found(rcache.lookup(test.nondet, r_tc.content_hash, RowHash{0}), tc_kernel));
            CRUCIBLE_FATAL_INVARIANT(rcache.lookup(test.nondet, r_strict.content_hash, RowHash{0}).is_none());
            CRUCIBLE_FATAL_INVARIANT(rcache.lookup(test.nondet, r_none.content_hash, RowHash{0}).is_none());
        });
    }

    // A fold that stops at five scalar arguments, or that ignores the
    // argument count, lets two different ops share a content hash and
    // collide in the kernel cache.  The inputs below pin both axes:
    // every list agrees on its first five entries, so a hash can only
    // separate them by counting the arguments or by reading past index
    // four.
    {
        // One frame on the arena builds the four ops and their scalars: five,
        // six, six with a different last value, and ten scalars.
        const ::fixy::ArenaRun<crucible::TraceEntry const, crucible::DagArena> scalar_ops_run =
            ::foundation::core::with_arena_frame(arena, [alloc = test.alloc](auto& frame) noexcept {
                auto ops_run = crucible::make_op_run(alloc, frame, 4);
                for (std::size_t position = 0; position < 4; ++position) {
                    crucible::hold_op(ops_run, position)->schema_hash = SchemaHash{0xAA};
                }
                crucible::TraceEntry::set_scalar_args(
                    frame, crucible::hold_op(ops_run, 0),
                    ::fixy::check::run_of(kTest, alloc, frame, int64_t{1}, 2, 3, 4, 5));
                crucible::TraceEntry::set_scalar_args(
                    frame, crucible::hold_op(ops_run, 1),
                    ::fixy::check::run_of(kTest, alloc, frame, int64_t{1}, 2, 3, 4, 5, 99));
                crucible::TraceEntry::set_scalar_args(
                    frame, crucible::hold_op(ops_run, 2),
                    ::fixy::check::run_of(kTest, alloc, frame, int64_t{1}, 2, 3, 4, 5, 7));
                crucible::TraceEntry::set_scalar_args(
                    frame, crucible::hold_op(ops_run, 3),
                    ::fixy::check::run_of(kTest, alloc, frame, int64_t{1}, 2, 3, 4, 5, 99, 100, 101, 102, 103));
                const auto& built = ops_run;
                return built.weaken();
            });
        const ::fixy::View<const crucible::TraceEntry> scalar_ops = scalar_ops_run.view();

        auto h_five = hash_one_op(scalar_ops, 0);
        auto h_six = hash_one_op(scalar_ops, 1);
        auto h_six_diff = hash_one_op(scalar_ops, 2);
        auto h_ten = hash_one_op(scalar_ops, 3);

        CRUCIBLE_TEST_ASSERT(kTest, h_five != h_six);
        CRUCIBLE_TEST_ASSERT(kTest, h_five != h_ten);
        CRUCIBLE_TEST_ASSERT(kTest, h_six != h_ten);

        CRUCIBLE_TEST_ASSERT(kTest, h_six != h_six_diff);

        auto h_six_again = hash_one_op(scalar_ops, 1);
        CRUCIBLE_TEST_ASSERT(kTest, h_six == h_six_again);

        ::fixy::report(::fixy::Sink::Out, "  scalar args: count and past-index-4 value axes both separate\n");
    }

    // The background thread folds a region's content hash one op at a
    // time as it drains the ring, while compute_content_hash folds the
    // same region from a span.  The two must agree bit for bit.
    //
    // The lambda below drives ContentHashFold exactly the way the
    // background thread's build_trace_from does: construct, fold each op
    // as it is populated, finish.  It is the production composition, not
    // a replica of it — a replica would re-spell the seed and the
    // finalizer and so could not witness a change to either.
    //
    // A count == 0 op and an op with no tensors are the two shapes the
    // two folds drift apart on first, so both appear here.
    {
        auto streaming_hash = [](::fixy::View<const crucible::TraceEntry> region_ops) {
            crucible::ContentHashFold fold{crucible::ContentHashFold::NoRecipe{}};
            for (const auto& op : region_ops)
                fold.fold(op);
            return fold.finish();
        };

        // A region of five ops of mixed shapes, which one frame on the arena
        // builds: no scalar and no tensor, three scalars, one scalar, five
        // scalars, and one input of the metadata under the schema of the
        // tensor.  Five values is the boundary a clamped fold stops at.  The
        // fold reads no producer and no slot id of an input.
        auto mixed_ops = [&arena, alloc = test.alloc](SchemaHash tensor_schema, crucible::TensorMeta const& meta) {
            return ::foundation::core::with_arena_frame(arena, [alloc, tensor_schema, &meta](auto& frame) noexcept {
                auto ops_run = crucible::make_op_run(alloc, frame, 5);
                crucible::hold_op(ops_run, 0)->schema_hash = SchemaHash{0x11};
                const auto three = crucible::hold_op(ops_run, 1);
                three->schema_hash = SchemaHash{0x22};
                crucible::TraceEntry::set_scalar_args(frame, three,
                                                      ::fixy::check::run_of(kTest, alloc, frame, int64_t{7}, 8, 9));
                const auto one = crucible::hold_op(ops_run, 2);
                one->schema_hash = SchemaHash{0x33};
                crucible::TraceEntry::set_scalar_args(frame, one,
                                                      ::fixy::check::run_of(kTest, alloc, frame, int64_t{42}));
                const auto five = crucible::hold_op(ops_run, 3);
                five->schema_hash = SchemaHash{0x44};
                crucible::TraceEntry::set_scalar_args(
                    frame, five, ::fixy::check::run_of(kTest, alloc, frame, int64_t{9}, 8, 7, 6, 5));
                const auto tensor = crucible::hold_op(ops_run, 4);
                tensor->schema_hash = tensor_schema;
                crucible::TraceEntry::set_inputs(frame, tensor, frame.array(alloc, 1, meta),
                                                 frame.array(alloc, 1, crucible::StorageSource{}),
                                                 frame.array(alloc, 1, crucible::SlotId{}));
                const auto& built = ops_run;
                return built.weaken();
            });
        };
        // The positions of the ops of a mixed region.
        constexpr std::size_t kEmpty = 0;
        constexpr std::size_t kOneScalar = 2;
        constexpr std::size_t kFiveScalars = 3;
        constexpr std::size_t kTensor = 4;

        // One region of mixed op shapes exercises the accumulator carry
        // from one op shape into the next.
        const auto mix_run = mixed_ops(SchemaHash{0x55}, crucible::TensorMeta{});
        const ::fixy::View<const crucible::TraceEntry> mix_sp = mix_run.view();
        for (std::size_t position = 0; position < mix_sp.size(); ++position) {
            const ::fixy::View<const crucible::TraceEntry> single =
                mix_sp.window(position, 1).expect("the region holds the op at the position");
            CRUCIBLE_TEST_ASSERT(kTest, streaming_hash(single) == crucible::compute_content_hash(single));
        }
        CRUCIBLE_TEST_ASSERT(kTest, streaming_hash(mix_sp) == crucible::compute_content_hash(mix_sp));

        // An op that carries no scalars and no tensors still perturbs the
        // accumulator, so it is not equivalent to an absent op.
        const ::fixy::View<const crucible::TraceEntry> empty_sp{};
        CRUCIBLE_TEST_ASSERT(kTest, crucible::compute_content_hash(empty_sp) != hash_one_op(mix_sp, kEmpty));

        ::fixy::report(::fixy::Sink::Out, "  streaming fold matches the span fold "
                                          "(count==0 / no-tensor / scalar / tensor / multi-op)\n");

        // Frozen content-hash vectors.
        //
        // The equivalence above is necessary and no longer sufficient.  The
        // seed, the per-op mix and the finalizer are one object now, so the
        // two producers move together: a change to any of the three keeps
        // them equal to each other and changes what they both produce.
        //
        // These vectors are what makes that change loud.  A region's content
        // hash is the compiler's cache key and is persisted in the Cipher,
        // so moving the format invalidates every stored hash and every
        // cached kernel.  That is a deliberate act, and it updates these
        // numbers in the same commit.
        //
        // The failure path prints what it got, so a deliberate move does not
        // need a separate harness to recover the new values.
        uint32_t moved_vectors = 0;
        auto golden = [&moved_vectors](::fixy::TextView what, crucible::ContentHash got, uint64_t want) {
            if (got.raw() == want) return;
            ++moved_vectors;
            // Every vector is reported before the abort, so one run recovers
            // the whole replacement set.  stderr, because the abort below
            // discards a block-buffered stdout.
            ::fixy::report(::fixy::Sink::Err,
                           "  content-hash vector '{}' moved: got 0x{}ULL, "
                           "frozen at 0x{}ULL\n",
                           what, ::fixy::Hex<16>{got.raw()}, ::fixy::Hex<16>{want});
        };

        // The tensor op above carries a default TensorMeta, whose dtype is
        // Undefined.  That was one of the two shapes the old wymix fold
        // collapsed on, so pinning a format against it would have frozen the
        // collapse rather than the format.  The fold is a fmix64 chain now
        // and neither shape is special, but the vectors keep using a tensor
        // with a real dtype and device: a vector should exercise the ordinary
        // path, and the two former collapse shapes have their own block below.
        crucible::TensorMeta real_input{};
        real_input.dtype = crucible::ScalarType::Float;
        real_input.device_type = crucible::DeviceType::CUDA;
        real_input.device_idx = 0;

        const auto real_mix_run = mixed_ops(SchemaHash{0x66}, real_input);
        const ::fixy::View<const crucible::TraceEntry> real_mix_sp = real_mix_run.view();

        // Moved 2026-09-15 when the fold became a single fmix64 chain.  The
        // empty-region vector is unchanged: an empty region never enters
        // fold_entry_, so it is the seed through the finalizer and nothing else.
        // Moved 2026-11-16 when each op folds the tags of its scalars, in one
        // more step of the chain.  Moved again the same day when each op
        // folds its depth, its tensor counts, the producer of each input and
        // the metadata of each output, and no slot id.  Moved 2026-12-10 when
        // each op folds its guard word after its schema.  The vectors with a
        // tensor moved 2026-12-24 when each input folds its source in place of
        // its producer op, and the source none is zero.  The vector with each
        // fact, the one with a storage offset, moved again the same day when
        // each lane of a tensor takes an independent constant.  The vectors with
        // a tensor moved once more when a tensor and its source fold in one
        // step.
        golden("empty region", crucible::compute_content_hash(empty_sp), 0x9CA066F1A4AB2EEAULL);
        golden("no-tensor op", hash_one_op(real_mix_sp, kEmpty), 0x80E6B26F4726BAADULL);
        golden("one scalar", hash_one_op(real_mix_sp, kOneScalar), 0x90DABEBFD1416ABFULL);
        golden("five scalars", hash_one_op(real_mix_sp, kFiveScalars), 0xD48091B5C17FE73AULL);
        golden("one tensor", hash_one_op(real_mix_sp, kTensor), 0xD1864049E32BCBE1ULL);
        // The region holds three present scalars as its second op.  An entry
        // holds each of its arrays, so the fold has no count-only op.
        golden("mixed five-op region", crucible::compute_content_hash(real_mix_sp), 0x2546AFE586D502A3ULL);

        // The recipe fold is part of the same format, so it is frozen too.
        constexpr crucible::FoldableRecipeHash golden_recipe = crucible::compute_recipe_hash(crucible::NumericalRecipe{
            .accum_dtype = crucible::ScalarType::Float,
            .out_dtype = crucible::ScalarType::Half,
            .reduction_algo = crucible::ReductionAlgo::PAIRWISE,
            .rounding = ::foundation::core::RoundingMode::RN,
            .scale_policy = crucible::ScalePolicy::NONE,
            .softmax = crucible::SoftmaxRecurrence::ONLINE_LSE,
            .determinism = crucible::ReductionDeterminism::BITEXACT_TC,
            .flags = {},
            .hash = {},
        });
        golden("mixed five-op region under a recipe", crucible::compute_content_hash(real_mix_sp, golden_recipe),
               0x69B67B3492B691D1ULL);

        // A tensor with each fact that the word of a tensor folds beside its
        // dims, its element type and its device: a rank of two, the sparse
        // layout, the negative and conjugate bits and a storage offset.
        // Frozen 2026-11-16 when the word took these facts.  The tensor of
        // the vectors above has the rank zero, the strided layout, no bit and
        // the offset zero, so its word did not move.
        const ::fixy::FixedArray<crucible::TensorDim, 2> fact_dims{crucible::tensor_dim(3), crucible::tensor_dim(4)};
        crucible::TensorMeta fact_input = real_input;
        fact_input.set_shape(crucible::contiguous_tensor_shape(crucible::TensorSizes{fact_dims.view()})
                                 .expect("a contiguous shape of rank 2"));
        fact_input.layout = crucible::Layout::Sparse;
        fact_input.set_flags(static_cast<uint8_t>(crucible::meta_flags::IS_NEG | crucible::meta_flags::IS_CONJ));
        fact_input.storage_offset = 5;
        const auto fact_run = mixed_ops(SchemaHash{0x66}, fact_input);
        golden("one tensor with each fact", hash_one_op(fact_run.view(), kTensor), 0x59BFAD9E396A4C57ULL);

        CRUCIBLE_TEST_ASSERT(kTest, moved_vectors == 0
                                        && "the region content-hash format changed: every persisted content hash and "
                                           "every cached kernel keyed on one is now stale");

        ::fixy::report(::fixy::Sink::Out, "  content-hash vectors frozen "
                                          "(seed, per-op mix, finalizer, recipe fold)\n");
    }

    // Regression pin for the absorbing-element collapse, fixed 2026-09-15.
    //
    // The per-tensor step used to be
    //     state = wymix(state ^ dim_hash, meta_packed)
    // and wymix(a, b) is lo(a*b) ^ hi(a*b), which has two absorbing values
    // for b.  wymix(a, 0) is 0, and wymix(a, ~0) is ~0 for every non-zero a.
    // Reaching either erased the whole region prefix: every op before the
    // tensor stopped contributing, and two regions differing only before that
    // op got the same content hash — on the value that keys the compiler's
    // cache.
    //
    // Both were reachable from ordinary metadata, which is why these two
    // metas and not some contrived pair:
    //
    //   meta_packed == ~0   The pack was
    //                         dtype | device_type << 8 | uint8(device_idx) << 16
    //                       and ScalarType is int8_t with Undefined == -1.
    //                       to_underlying gave int8_t(-1), which
    //                       sign-extended to 0xFFFF'FFFF'FFFF'FFFF and swamped
    //                       each other field.  Any op whose first input was
    //                       an undefined optional tensor landed here.  Since
    //                       version 20 of the image, each field of the pack
    //                       is the byte of its value, so this meta packs to
    //                       0x00FF'00FF: the byte of the host index and the
    //                       byte of Undefined.
    //
    //   meta_packed == 0    ScalarType::Byte is 0, DeviceType::CPU is 0, and
    //                       device index 0 is ordinary, so a uint8 tensor on
    //                       the first CPU device packs to zero.  The content
    //                       hash was then 0, which is the KernelCache's
    //                       empty-slot sentinel and what make_region's
    //                       postcondition refuses.
    //
    // The fold is a chain of fmix64 now.  fmix64 is a permutation of the
    // 64-bit words, so no input can erase the accumulator and neither meta is
    // special any more.  These assertions are the other side of the ones that
    // used to pin the defect: same two metas, opposite expectation.
    {
        // A region of two ops, which one frame on the arena builds: an op of
        // the first schema with no tensor, then an op of the schema 0x5555
        // with one input of the metadata.  The fold reads no producer and no
        // slot id of an input.
        auto tensor_second = [&arena, alloc = test.alloc](uint64_t first_schema, crucible::TensorMeta const& meta) {
            return ::foundation::core::with_arena_frame(arena, [alloc, first_schema, &meta](auto& frame) noexcept {
                auto ops_run = crucible::make_op_run(alloc, frame, 2);
                crucible::hold_op(ops_run, 0)->schema_hash = SchemaHash{first_schema};
                const auto tensor = crucible::hold_op(ops_run, 1);
                tensor->schema_hash = SchemaHash{0x5555};
                crucible::TraceEntry::set_inputs(frame, tensor, frame.array(alloc, 1, meta),
                                                 frame.array(alloc, 1, crucible::StorageSource{}),
                                                 frame.array(alloc, 1, crucible::SlotId{}));
                const auto& built = ops_run;
                return built.weaken();
            });
        };
        // The position of the op with the tensor.
        constexpr std::size_t kTensorOp = 1;

        // dtype Undefined == -1
        const crucible::TensorMeta undefined_meta{};
        crucible::TensorMeta zero_packed{};
        zero_packed.dtype = crucible::ScalarType::Byte;
        zero_packed.device_type = crucible::DeviceType::CPU;
        zero_packed.device_idx = 0;
        const ::foundation::core::FixedArray<crucible::TensorMeta, 2> collapse_metas{undefined_meta, zero_packed};

        for (const crucible::TensorMeta& meta : collapse_metas.view()) {
            const auto region_a = tensor_second(0xAAAA, meta);
            const auto region_b = tensor_second(0xBBBB, meta);
            const auto h_a = crucible::compute_content_hash(region_a.view());
            const auto h_b = crucible::compute_content_hash(region_b.view());
            CRUCIBLE_TEST_ASSERT(kTest,
                                 h_a != h_b
                                     && "absorbing-element collapse is back: two regions differing only in the op "
                                        "BEFORE the tensor now share a content hash, so the prefix stopped "
                                        "contributing");
        }

        // The zero-packed case used to produce the sentinel hash outright.
        const auto zero_packed_run = tensor_second(0xAAAA, zero_packed);
        CRUCIBLE_TEST_ASSERT(kTest,
                             hash_one_op(zero_packed_run.view(), kTensorOp).raw() != 0
                                 && "a uint8 tensor on CPU:0 hashes to the KernelCache empty-slot sentinel again");

        // A single mix is xor-symmetric, so a fold flattened into one xor
        // would stop telling op order apart.  The chain is what carries it.
        const auto forward_ops = two_ops(arena, SchemaHash{0x1111}, SchemaHash{0x2222});
        const auto reversed_ops = two_ops(arena, SchemaHash{0x2222}, SchemaHash{0x1111});
        const crucible::ContentHash forward = crucible::compute_content_hash(forward_ops.view());
        const crucible::ContentHash reversed = crucible::compute_content_hash(reversed_ops.view());
        CRUCIBLE_TEST_ASSERT(kTest, forward != reversed
                                        && "the fold lost op-order sensitivity: it was flattened into a single xor");

        ::fixy::report(::fixy::Sink::Out, "  absorbing-element collapse repaired and pinned "
                                          "(dtype Undefined, zero-packed metadata, op order)\n");
    }

    // ── A recipe-blind content hash collides across numerics ──────────
    //
    // The content hash is the compiler's cache key. Two regions with
    // byte-identical ops under different ReductionDeterminism tiers are
    // different computations and must not share a slot: a kernel compiled
    // under BITEXACT_STRICT answering a lookup made under UNORDERED is a
    // wrong answer, not a slow one.
    //
    // The first assertion is the collision itself, and it is not a bug to be
    // fixed -- it is what a hash that omits the recipe necessarily does, and
    // it is here so the cost of omitting one is written down. The second is
    // the repair: fold the recipe and the two separate. The third is the part
    // that had gone wrong in practice, and it is a compile-time property
    // rather than a runtime one, so it is asserted where it lives -- at
    // ContentHashFold's deleted default constructor, which is what stops a
    // producer from reaching the first case by saying nothing at all.
    {
        const auto numerics_ops = two_ops(arena, SchemaHash{0xAC01}, SchemaHash{0xAC02});
        const ::fixy::View<const crucible::TraceEntry> numerics_sp = numerics_ops.view();

        constexpr crucible::FoldableRecipeHash unordered = crucible::compute_recipe_hash(crucible::NumericalRecipe{
            .accum_dtype = crucible::ScalarType::Float,
            .out_dtype = crucible::ScalarType::Float,
            .reduction_algo = crucible::ReductionAlgo::PAIRWISE,
            .rounding = ::foundation::core::RoundingMode::RN,
            .scale_policy = crucible::ScalePolicy::NONE,
            .softmax = crucible::SoftmaxRecurrence::ONLINE_LSE,
            .determinism = crucible::ReductionDeterminism::UNORDERED,
            .flags = {},
            .hash = {},
        });
        constexpr crucible::FoldableRecipeHash strict = crucible::compute_recipe_hash(crucible::NumericalRecipe{
            .accum_dtype = crucible::ScalarType::Float,
            .out_dtype = crucible::ScalarType::Float,
            .reduction_algo = crucible::ReductionAlgo::PAIRWISE,
            .rounding = ::foundation::core::RoundingMode::RN,
            .scale_policy = crucible::ScalePolicy::NONE,
            .softmax = crucible::SoftmaxRecurrence::ONLINE_LSE,
            .determinism = crucible::ReductionDeterminism::BITEXACT_STRICT,
            .flags = {},
            .hash = {},
        });
        static_assert(unordered != strict, "two determinism tiers must intern to different recipe hashes");

        // What a recipe-blind producer computes: one key for both tiers.
        const auto blind = crucible::compute_content_hash(numerics_sp);
        CRUCIBLE_TEST_ASSERT(kTest,
                             blind == crucible::compute_content_hash(numerics_sp)
                                 && "a recipe-blind hash is a function of the ops alone, so both tiers land on it");

        // What a recipe-aware producer computes: one key per tier.
        const auto keyed_unordered = crucible::compute_content_hash(numerics_sp, unordered);
        const auto keyed_strict = crucible::compute_content_hash(numerics_sp, strict);
        CRUCIBLE_TEST_ASSERT(kTest,
                             keyed_unordered != keyed_strict
                                 && "the recipe left the content hash: two numerics tiers over identical ops "
                                    "now share a KernelCache slot, so a lookup under one is served the other's kernel");
        CRUCIBLE_TEST_ASSERT(kTest, keyed_unordered != blind && keyed_strict != blind
                                        && "folding a recipe must move the hash off the no-recipe value, or the "
                                           "recipe-aware and recipe-blind keys alias");

        // The hole that let production reach the first case: a fold that
        // could be built without answering the recipe question at all.
        static_assert(!std::is_default_constructible_v<crucible::ContentHashFold>,
                      "ContentHashFold is default-constructible again: a producer can build a "
                      "recipe-blind cache key by omission, which is how the runtime path got one");
        static_assert(std::is_constructible_v<crucible::ContentHashFold, crucible::ContentHashFold::NoRecipe>);
        static_assert(std::is_constructible_v<crucible::ContentHashFold, crucible::FoldableRecipeHash>);
        static_assert(std::is_constructible_v<crucible::ContentHashFold, crucible::FoldableNumericsHash>);
        // A fold takes no recipe and no bare hash, so a recipe that no door
        // hashed, a zero hash and the marker do not reach it.
        static_assert(!std::is_constructible_v<crucible::ContentHashFold, const crucible::NumericalRecipe&>);
        static_assert(!std::is_constructible_v<crucible::ContentHashFold, crucible::RecipeHash>);
        static_assert(!std::is_constructible_v<crucible::ContentHashFold, crucible::NumericsHash>);

        ::fixy::report(::fixy::Sink::Out,
                       "  content hash separates numerics tiers; a fold cannot omit the recipe question\n");
    }

    // ── make_loop's preconditions actually fire ───────────────────────
    //
    // These are runtime checks and handle_contract_violation is [[noreturn]],
    // so a violation cannot be observed in-process.  Each refused call runs
    // in a child through expect_dies of the Check family, which requires
    // SIGABRT and the violated condition on the standard error of the child.
    // A well-formed loop runs in the test process.
    {
        ::fixy::TestRunnerCtx const runner{::foundation::effects::testing::test()};

        // A body of one op and its end, in the arena of the frame.
        auto make_body = [&test](auto& frame) noexcept {
            auto body_ops_run = crucible::make_op_run(test.alloc, frame, 1);
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<crucible::TraceEntry> const body_ops = body_ops_run.view();
            body_ops.get(0).expect("the run holds one op")->schema_hash = SchemaHash{0x6AA6};
            auto const body = crucible::make_region(test.alloc, frame, body_ops_run);
            auto const body_end = crucible::make_terminal(test.alloc, frame);
            frame.store(body, &crucible::TraceNode::next, body_end);
            return body;
        };

        // Each child builds its own arena: the parent's arena must not carry
        // a bump from a child that was about to abort.
        auto make = [&](crucible::LoopTermKind kind, uint32_t count, float epsilon) {
            return [&, kind, count, epsilon] {
                ::fixy::BumpArena<crucible::DagArena> child_arena = ::fixy::mint_bump_arena<crucible::DagArena>(
                    ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 12});
                ::foundation::core::with_arena_frame(child_arena, [&](auto& frame) noexcept {
                    auto const body = make_body(frame);
                    auto no_edges = frame.array(test.alloc, std::size_t{0}, crucible::FeedbackEdge{});
                    crucible::LoopNode& node =
                        *crucible::make_loop(test.alloc, frame, body, crucible::compute_body_content_hash(*body),
                                             no_edges, kind, count, epsilon);
                    // Keeps the optimizer from deciding the call had no
                    // effect and eliding the clause along with it.
                    asm volatile("" ::"r"(&node) : "memory");
                });
            };
        };

        // The control.  A well-formed UNTIL loop, and REPEAT with a zero
        // count, which runs the body no times and continues, run in the test
        // process.  If one aborts, the guard is over-tight.
        make(crucible::LoopTermKind::UNTIL, 3, 0.125f)();
        make(crucible::LoopTermKind::REPEAT, 0, 0.0f)();

        // NaN compares false against everything, so it passed the guard this
        // replaced -- `!(epsilon < 0.0f)` -- and reached the bit_cast in the
        // termination hash, where it is 2^24-2 distinct values.  An infinite
        // convergence threshold is not a threshold.
        constexpr ::fixy::TextView kNotFinite{"foundation: contract violation: ::fixy::fp::is_finite(epsilon)"};
        ::fixy::check::expect_dies(
            runner, make(crucible::LoopTermKind::UNTIL, 3, std::numeric_limits<float>::quiet_NaN()), kNotFinite);
        ::fixy::check::expect_dies(
            runner, make(crucible::LoopTermKind::UNTIL, 3, -std::numeric_limits<float>::quiet_NaN()), kNotFinite);
        ::fixy::check::expect_dies(
            runner, make(crucible::LoopTermKind::UNTIL, 3, std::numeric_limits<float>::infinity()), kNotFinite);
        ::fixy::check::expect_dies(runner, make(crucible::LoopTermKind::UNTIL, 3, -1.0f),
                                   ::fixy::TextView{"foundation: contract violation: epsilon >= 0.0f"});

        // An UNTIL count of zero says the loop never ran. replay would walk
        // it zero times and report success.
        ::fixy::check::expect_dies(
            runner, make(crucible::LoopTermKind::UNTIL, 0, 0.125f),
            ::fixy::TextView{"foundation: contract violation: term_kind != LoopTermKind::UNTIL || repeat_count > 0u"});

        ::fixy::report(::fixy::Sink::Out,
                       "  make_loop rejects NaN, infinite and negative epsilon, and an UNTIL count of zero\n");

        // A loaded branch keeps an arm with no target until a caller
        // resolves it.  The merkle hash of such a branch ends the process
        // with its reason, and it reads no null node.
        auto hash_unresolved_branch = [&] {
            ::fixy::BumpArena<crucible::DagArena> child_arena = ::fixy::mint_bump_arena<crucible::DagArena>(
                ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 12});
            ::foundation::core::with_arena_frame(child_arena, [&test](auto& frame) noexcept {
                auto const branch = crucible::mint_dag_node<crucible::BranchNode>(test.alloc, frame);
                auto arms = frame.template build_array<crucible::BranchNode::Arm>(
                    test.alloc, ::fixy::ElementCount{1},
                    [](::fixy::RunStart) noexcept { return crucible::BranchNode::Arm{1}; });
                frame.store(branch, &crucible::BranchNode::arm_run, arms);
                crucible::recompute_merkle(*branch);
                // The child prints the hash only when the hash returns.
                ::fixy::report(::fixy::Sink::Out, "  the hash of the unresolved branch: {}\n",
                               branch->merkle_hash.raw());
            });
        };
        ::fixy::check::expect_dies(runner, hash_unresolved_branch,
                                   ::fixy::TextView{"an arm of the branch has no target"});

        ::fixy::report(::fixy::Sink::Out, "  the hash of a branch with an unresolved arm ends the process\n");

        // The door of a walk that knows the kind gives the node of its kind,
        // and it ends the process on a node of a different kind.  The child
        // prints a field of the node only when the door returns.
        enum class Door : uint8_t {
            REGION,
            BRANCH,
            LOOP
        };
        auto open_door = [&](crucible::TraceNodeKind node_kind, Door door) {
            return [&, node_kind, door] {
                ::fixy::BumpArena<crucible::DagArena> child_arena = ::fixy::mint_bump_arena<crucible::DagArena>(
                    ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 12});
                ::foundation::core::with_arena_frame(child_arena, [&](auto& frame) noexcept {
                    auto const body = make_body(frame);
                    auto no_edges = frame.array(test.alloc, std::size_t{0}, crucible::FeedbackEdge{});
                    crucible::TraceNode& loop_node =
                        *crucible::make_loop(test.alloc, frame, body, crucible::compute_body_content_hash(*body),
                                             no_edges, crucible::LoopTermKind::REPEAT, 1);
                    crucible::TraceNode& node = node_kind == crucible::TraceNodeKind::LOOP ? loop_node : *body;
                    uint32_t field = 0;
                    switch (door) {
                        case Door::REGION:
                            field = node.expect_region()->num_ops();
                            break;
                        case Door::BRANCH:
                            field = node.expect_branch()->num_arms();
                            break;
                        case Door::LOOP:
                            field = node.expect_loop()->repeat_count;
                            break;
                        default:
                            ::fixy::unreachable();
                    }
                    ::fixy::report(::fixy::Sink::Out, "  the door gave a node with the field {}\n", field);
                });
            };
        };
        // The door of a region opens a region, and the door of a loop opens a
        // loop, in the test process.
        open_door(crucible::TraceNodeKind::REGION, Door::REGION)();
        open_door(crucible::TraceNodeKind::LOOP, Door::LOOP)();
        // The door of the class family tests the tag (expect_member of
        // foundation/core/ClassFamily.h).
        constexpr ::fixy::TextView kTagRefusal{"foundation: fatal invariant failed: has_tag_of_member"};
        ::fixy::check::expect_dies(runner, open_door(crucible::TraceNodeKind::REGION, Door::BRANCH), kTagRefusal);
        ::fixy::check::expect_dies(runner, open_door(crucible::TraceNodeKind::REGION, Door::LOOP), kTagRefusal);
        ::fixy::check::expect_dies(runner, open_door(crucible::TraceNodeKind::LOOP, Door::REGION), kTagRefusal);

        ::fixy::report(::fixy::Sink::Out, "  the door of a known kind refuses a node of a different kind\n");

        // A node takes the kind of its class from its build, with no write of
        // a builder.  Before the class family, a LoopNode that no builder
        // tagged had the kind REGION, so as_region gave it as a region.
        ::fixy::BumpArena<crucible::DagArena> kind_arena = ::fixy::mint_bump_arena<crucible::DagArena>(
            ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 12});
        ::foundation::core::with_arena_frame(kind_arena, [&test](auto& frame) noexcept {
            crucible::TraceNode const& terminal = *crucible::mint_dag_node<crucible::TraceNode>(test.alloc, frame);
            crucible::TraceNode const& region = *crucible::mint_dag_node<crucible::RegionNode>(test.alloc, frame);
            crucible::TraceNode const& branch = *crucible::mint_dag_node<crucible::BranchNode>(test.alloc, frame);
            crucible::TraceNode const& loop = *crucible::mint_dag_node<crucible::LoopNode>(test.alloc, frame);
            CRUCIBLE_TEST_ASSERT(kTest, terminal.kind == crucible::TraceNodeKind::TERMINAL);
            CRUCIBLE_TEST_ASSERT(kTest, region.kind == crucible::TraceNodeKind::REGION);
            CRUCIBLE_TEST_ASSERT(kTest, branch.kind == crucible::TraceNodeKind::BRANCH);
            CRUCIBLE_TEST_ASSERT(kTest, loop.kind == crucible::TraceNodeKind::LOOP);
            CRUCIBLE_TEST_ASSERT(kTest, loop.as_loop().is_some() && loop.as_region().is_none());
            CRUCIBLE_TEST_ASSERT(kTest, terminal.as_region().is_none() && terminal.as_branch().is_none()
                                            && terminal.as_loop().is_none());
            CRUCIBLE_TEST_ASSERT(kTest, region.as_region().is_some() && region.as_branch().is_none());
            CRUCIBLE_TEST_ASSERT(kTest, branch.as_branch().is_some() && branch.as_loop().is_none());
        });

        ::fixy::report(::fixy::Sink::Out, "  each node class takes its kind from its build\n");

        // The door of the inputs and of the outputs takes each array of the
        // count together, so an array of a different count ends the process.
        // No door sets a count with no array, so no array is absent at a
        // count above zero.
        // Each call builds one op in a frame on an arena of its own, with two
        // metadata and slot_count slot ids.  The refusal is a call of
        // fixy::fatal, which the optimizer keeps.
        auto set_inputs = [alloc = test.alloc](std::size_t slot_count) {
            return [alloc, slot_count] {
                ::fixy::BumpArena<crucible::DagArena> entry_arena = ::fixy::mint_bump_arena<crucible::DagArena>(
                    ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{4096}});
                ::foundation::core::with_arena_frame(entry_arena, [alloc, slot_count](auto& frame) noexcept -> void {
                    auto ops_run = crucible::make_op_run(alloc, frame, 1);
                    crucible::TraceEntry::set_inputs(frame, crucible::hold_op(ops_run, 0),
                                                     frame.array(alloc, 2, crucible::TensorMeta{}),
                                                     frame.array(alloc, 2, crucible::StorageSource{}),
                                                     frame.array(alloc, slot_count, crucible::SlotId{}));
                });
            };
        };
        auto set_outputs = [alloc = test.alloc](std::size_t slot_count) {
            return [alloc, slot_count] {
                ::fixy::BumpArena<crucible::DagArena> entry_arena = ::fixy::mint_bump_arena<crucible::DagArena>(
                    ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{4096}});
                ::foundation::core::with_arena_frame(entry_arena, [alloc, slot_count](auto& frame) noexcept -> void {
                    auto ops_run = crucible::make_op_run(alloc, frame, 1);
                    crucible::TraceEntry::set_outputs(frame, crucible::hold_op(ops_run, 0),
                                                      frame.array(alloc, 2, crucible::TensorMeta{}),
                                                      frame.array(alloc, 2, crucible::StorageSource{}),
                                                      frame.array(alloc, slot_count, crucible::SlotId{}));
                });
            };
        };
        // Arrays of one count pass in the test process.
        set_inputs(2)();
        set_outputs(2)();
        constexpr ::fixy::TextView kOtherCount{
            "foundation: fatal: RunSet::set got a run of 1 elements for a slot of the count 2"};
        ::fixy::check::expect_dies(runner, set_inputs(1), kOtherCount);
        ::fixy::check::expect_dies(runner, set_outputs(1), kOtherCount);

        ::fixy::report(::fixy::Sink::Out, "  an entry refuses arrays of two counts for one kind\n");
    }

    ::fixy::check::pass(kTest, "test_merkle_dag: all tests passed\n");
    return 0;
}
