// Two tensors with different lanes have two words (pack_tensor_word of
// crucible/MerkleDag.h).
//
// The guard word of an op and the content hash of a region fold the word of
// each input.  With one word for two shapes, the guard does not see the change
// of a shape, and one content hash names two programs.
//
// The check file of crucible/DimHash.h proves the words of two descriptors that
// differ in one lane or in two lanes.  A slice with a new extent and a new
// offset is such a pair.  A reshape, a transpose or an expand changes more
// lanes, and no proof covers it.  So this test makes the descriptors of many
// small views, and compares each pair of them by a sort of their words.

#include <crucible/DimHash.h>
#include <crucible/MerkleDag.h>
#include <crucible/TensorMeta.h>
#include <fixy/Core.h>
#include <fixy/Reductions.h>
#include <foundation/reflect/Mix.h>

#include <cstdint>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The largest rank of a view of the test.
constexpr std::size_t kMostAxes = 3;
using Lanes = ::fixy::FixedArray<int64_t, kMostAxes>;

// A strided view: the extent and the stride of each axis below the rank, the
// offset of its first element, and the source of its storage in a region.
struct StridedView {
    Lanes sizes{};
    Lanes strides{};
    std::size_t rank = 0;
    int64_t offset = 0;
    crucible::StorageSource source{};
};

[[nodiscard]] int64_t lane_of(Lanes const& lanes, std::size_t axis) {
    return *lanes.view().get(axis).expect("an axis is below the most axes of a view");
}

void set_lane(Lanes& lanes, std::size_t axis, int64_t value) {
    lanes.set(::fixy::Index<kMostAxes>::check(axis).expect("an axis is below the most axes of a view"), value);
}

[[nodiscard]] StridedView view_of_rank_two(int64_t rows, int64_t columns, int64_t row_stride, int64_t column_stride,
                                           int64_t offset = 0) {
    StridedView view{.rank = 2, .offset = offset};
    set_lane(view.sizes, 0, rows);
    set_lane(view.sizes, 1, columns);
    set_lane(view.strides, 0, row_stride);
    set_lane(view.strides, 1, column_stride);
    return view;
}

[[nodiscard]] StridedView view_of_rank_one(int64_t extent, int64_t stride, int64_t offset) {
    StridedView view{.rank = 1, .offset = offset};
    set_lane(view.sizes, 0, extent);
    set_lane(view.strides, 0, stride);
    return view;
}

// The word of a view, as the content hash folds it.  The guard word folds the
// word of a view with no source.
[[nodiscard]] uint64_t word_of(StridedView const& view) {
    ::fixy::FixedArray<crucible::TensorDim, kMostAxes> sizes{crucible::tensor_dim(0), crucible::tensor_dim(0),
                                                             crucible::tensor_dim(0)};
    ::fixy::FixedArray<crucible::TensorDim, kMostAxes> strides = sizes;
    for (std::size_t axis = 0; axis < view.rank; ++axis) {
        const ::fixy::Index<kMostAxes> lane = ::fixy::Index<kMostAxes>::check(axis).expect("the rank fits the lanes");
        sizes.set(lane, crucible::tensor_dim(lane_of(view.sizes, axis)));
        strides.set(lane, crucible::tensor_dim(lane_of(view.strides, axis)));
    }
    crucible::TensorMeta meta{};
    meta.set_shape(crucible::mint_tensor_shape(
                       crucible::TensorSizes{sizes.view().window(0, view.rank).expect("the rank fits the lanes")},
                       crucible::TensorStrides{strides.view().window(0, view.rank).expect("the rank fits the lanes")})
                       .expect("a rank and small lanes make a shape"));
    meta.dtype = crucible::ScalarType::Float;
    meta.storage_offset = view.offset;
    const uint64_t word = crucible::pack_tensor_word(meta, crucible::detail::dim_hash_scalar_det(meta), view.source);
    CRUCIBLE_TEST_ASSERT(
        kTest, word == crucible::pack_tensor_word(meta, crucible::detail::dim_hash_simd_det(meta), view.source)
                   && "the two routines give one word");
    return word;
}

// A key of a view that mixes each of its numbers in a step of its own.  So two
// views with two keys are different.
[[nodiscard]] uint64_t identity_of(StridedView const& view) {
    uint64_t state = ::foundation::reflect::combine_ids(view.rank, ::fixy::bit_cast<uint64_t>(view.offset));
    state = ::foundation::reflect::combine_ids(state, uint64_t{view.source.bits()});
    for (std::size_t axis = 0; axis < view.rank; ++axis) {
        state = ::foundation::reflect::combine_ids(state, ::fixy::bit_cast<uint64_t>(lane_of(view.sizes, axis)));
        state = ::foundation::reflect::combine_ids(state, ::fixy::bit_cast<uint64_t>(lane_of(view.strides, axis)));
    }
    return state;
}

// Gives body the vectors with 1 to 64 elements, the strides 0 to 4 and the
// offsets 0 to 63, as the slices of a vector and of an expanded number have
// them.
template <class Body>
void for_each_vector(Body&& body) {
    for (int64_t extent = 1; extent <= 64; ++extent) {
        for (int64_t stride = 0; stride <= 4; ++stride) {
            for (int64_t offset = 0; offset < 64; ++offset)
                body(view_of_rank_one(extent, stride, offset));
        }
    }
}

// Gives body the vectors with 1 to 16 elements and the offsets 0 to 3 on each of
// 32 external storages, and on each of four outputs of 32 ops.
template <class Body>
void for_each_source(Body&& body) {
    for (int64_t extent = 1; extent <= 16; ++extent) {
        for (int64_t offset = 0; offset < 4; ++offset) {
            StridedView view = view_of_rank_one(extent, 1, offset);
            for (uint32_t number = 0; number < 32; ++number) {
                view.source = crucible::StorageSource::of_external(crucible::ExternalStorage{number});
                body(view);
                for (uint8_t port = 0; port < 4; ++port) {
                    view.source = crucible::StorageSource::of_output(crucible::OpIndex{number}, port);
                    body(view);
                }
            }
        }
    }
}

// Gives body the views of one dense tensor: a transpose of two axes or none, a
// slice of one axis with a start, a step and a length, and an expand of each
// axis with one element.
template <class Body>
void for_each_view_of(StridedView const& dense, Body&& body) {
    constexpr ::fixy::FixedArray<int64_t, 5> kExpands{1, 2, 3, 4, 6};
    for (std::size_t first = 0; first < dense.rank; ++first) {
        for (std::size_t second = first; second < dense.rank; ++second) {
            // Two equal axes swap nothing, and one such pair is enough.
            if (first == second && first != 0) continue;
            StridedView turned = dense;
            set_lane(turned.sizes, first, lane_of(dense.sizes, second));
            set_lane(turned.sizes, second, lane_of(dense.sizes, first));
            set_lane(turned.strides, first, lane_of(dense.strides, second));
            set_lane(turned.strides, second, lane_of(dense.strides, first));
            for (std::size_t axis = 0; axis < dense.rank; ++axis) {
                const int64_t extent = lane_of(turned.sizes, axis);
                const int64_t stride = lane_of(turned.strides, axis);
                for (int64_t start = 0; start < ::fixy::min(extent, int64_t{2}); ++start) {
                    for (int64_t step = 1; step <= 2; ++step) {
                        for (int64_t length = 1; start + (length - 1) * step < extent; ++length) {
                            for (int64_t const expand : kExpands.view()) {
                                StridedView view = turned;
                                set_lane(view.sizes, axis, length);
                                set_lane(view.strides, axis, stride * step);
                                view.offset = start * stride;
                                for (std::size_t unit = 0; expand != 1 && unit < dense.rank; ++unit) {
                                    if (lane_of(view.sizes, unit) != 1) continue;
                                    set_lane(view.sizes, unit, expand);
                                    set_lane(view.strides, unit, 0);
                                }
                                body(view);
                            }
                        }
                    }
                }
            }
        }
    }
}

// Gives body the views of each dense tensor of rank two with the extents 1 to
// 12, and of rank three with the extents 1 to 5.  Each reshape of such a tensor
// to such a shape is one of these tensors.
template <class Body>
void for_each_matrix_and_cube(Body&& body) {
    for (int64_t rows = 1; rows <= 12; ++rows) {
        for (int64_t columns = 1; columns <= 12; ++columns)
            for_each_view_of(view_of_rank_two(rows, columns, columns, 1), body);
    }
    for (int64_t planes = 1; planes <= 5; ++planes) {
        for (int64_t rows = 1; rows <= 5; ++rows) {
            for (int64_t columns = 1; columns <= 5; ++columns) {
                StridedView dense{.rank = 3};
                set_lane(dense.sizes, 0, planes);
                set_lane(dense.sizes, 1, rows);
                set_lane(dense.sizes, 2, columns);
                set_lane(dense.strides, 0, rows * columns);
                set_lane(dense.strides, 1, columns);
                set_lane(dense.strides, 2, 1);
                for_each_view_of(dense, body);
            }
        }
    }
}

// The word of a view and its key.
struct Row {
    uint64_t word = 0;
    uint64_t identity = 0;
};

// Two views with one word are one view.  The sort puts the rows of one word
// side by side, so one pass compares each pair.  O(n log n) in the views.
void test_each_pair_of_small_views() {
    std::size_t count = 0;
    const auto count_view = [&count](StridedView const&) noexcept { ++count; };
    for_each_vector(count_view);
    for_each_source(count_view);
    for_each_matrix_and_cube(count_view);

    const auto alloc = ::foundation::effects::testing::test().alloc;
    const auto heap_count = ::fixy::HeapCount<Row>::expect_fits(count, "the rows of the test fit a layout");
    ::fixy::HeapArray<Row> rows = ::fixy::mint_heap_array(alloc, heap_count, Row{});
    ::fixy::HeapArray<Row> scratch = ::fixy::mint_heap_array(alloc, heap_count, Row{});
    std::size_t filled = 0;
    const auto add_view = [&rows, &filled](StridedView const& view) {
        rows.set(filled, Row{.word = word_of(view), .identity = identity_of(view)});
        ++filled;
    };
    for_each_vector(add_view);
    for_each_source(add_view);
    for_each_matrix_and_cube(add_view);
    CRUCIBLE_TEST_ASSERT(kTest, filled == count);

    rows = ::fixy::with_mut(std::move(rows), [&scratch](auto elements) noexcept {
        scratch = ::fixy::with_mut(std::move(scratch), [&elements](auto room) noexcept {
            ::fixy::sort_stably(std::move(elements), std::move(room), ::fixy::order_by_key(&Row::word))
                .expect("a sort of the rows with a scratch of the same count");
        });
    });

    std::size_t different = 0;
    std::size_t collisions = 0;
    Row previous{};
    bool is_first = true;
    for (Row const& row : rows.view()) {
        const bool is_new_word = is_first || row.word != previous.word;
        if (is_new_word) ++different;
        if (!is_new_word && row.identity != previous.identity) ++collisions;
        previous = row;
        is_first = false;
    }
    ::fixy::check::pass(kTest, "  {} views, {} words, {} collisions\n", count, different, collisions);
    CRUCIBLE_TEST_ASSERT(kTest, different > 30000 && "the test holds many different views");
    CRUCIBLE_TEST_ASSERT(kTest, collisions == 0 && "two views with different lanes have one word");
    ::fixy::check::pass(kTest, "  test_each_pair_of_small_views: PASSED\n");
}

// Pairs whose products are equal for constants that are multiples of one seed:
// the head of a matrix with two times the rows and the columns, a slice with
// two times the extent and the offset, a vector of 9 elements and every second
// one of 18, and an expanded number.
void test_pairs_with_equal_products() {
    CRUCIBLE_TEST_ASSERT(kTest, word_of(view_of_rank_two(2, 1, 16, 1)) != word_of(view_of_rank_two(4, 2, 16, 1)));
    CRUCIBLE_TEST_ASSERT(kTest, word_of(view_of_rank_two(4, 2, 16, 1)) != word_of(view_of_rank_two(6, 3, 16, 1)));
    CRUCIBLE_TEST_ASSERT(kTest, word_of(view_of_rank_two(2, 1, 0, 0)) != word_of(view_of_rank_two(4, 2, 0, 0)));
    CRUCIBLE_TEST_ASSERT(kTest, word_of(view_of_rank_one(17, 1, 1)) != word_of(view_of_rank_one(34, 1, 2)));
    CRUCIBLE_TEST_ASSERT(kTest, word_of(view_of_rank_one(9, 1, 0)) != word_of(view_of_rank_one(18, 2, 0)));
    ::fixy::check::pass(kTest, "  test_pairs_with_equal_products: PASSED\n");
}

}  // namespace

int main() {
    test_pairs_with_equal_products();
    test_each_pair_of_small_views();
    ::fixy::check::pass(kTest, "test_tensor_words: ALL PASSED\n");
    return 0;
}
