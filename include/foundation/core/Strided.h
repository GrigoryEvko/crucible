#pragma once

// The strided views of the Region family: the elements of a tensor of rank R
// in one run, with a size and a stride for each axis.
//
//   StridedView<T, Rank>   the view of a static rank from 0 to
//                       max_strided_rank
//   StridedView<T>         the view of a dynamic rank (dynamic_rank): the rank
//                       is a value from 0 to max_strided_rank
//
// A size and a stride count elements, not bytes.  A stride is zero or more,
// so the element at the zero index has the lowest address of the view.  The
// element at the index (i0, ..., iR-1) is the element at the zero index plus
// i0 * stride0 + ... + iR-1 * strideR-1.  No member and no free function of
// this header gives the address of an element, so the view never exposes its
// pointer.  A view owns nothing, and it copies freely, as a View does.  Two
// indexes of a view with a stride of zero, or with strides that overlap, read
// one element.  The view of a broadcast thus has a const element.
//
// Door
//   mint_strided_view(run, sizes, strides, offset)
//                       the view of the elements of the View run from the
//                       position offset, or no value.  The rank is the fixed
//                       extent of sizes or of strides, or a dynamic rank when
//                       the two have a dynamic extent
//
// Invariant of a view
//   - The count of the elements, the product of the sizes, is at most
//     max_strided_count, and so is each size.
//   - When the view holds an element, each element lies inside the run of
//     the door.  The door proves the highest offset inside the run with
//     checked arithmetic, and each operation keeps the set of offsets or
//     makes it smaller.
// So a read at an index below the sizes needs no check.
//
// Reads
//   rank(), count()     the rank, and the count of the elements
//   sizes(), strides()  the View of the sizes and of the strides, of rank()
//                       elements
//   size(axis), stride(axis)
//                       the size and the stride of an axis of a static rank
//   is_dense()          true when the strides are the strides of the
//                       row-major order of the sizes, for each axis with a
//                       size above one
//
// Operations
// Each operation makes a view of the same run, changes only the sizes, the
// strides and the element at the zero index, and costs O(rank).  An axis of a
// static rank is an Index<Rank>, so an axis past the rank does not compile.
// An axis of a dynamic rank is a number, and an axis at or past the rank
// gives no value.
//   transpose(a, b)     the axes a and b change places
//   permute(order)      the axis order[i] of this view is the axis i of the
//                       result, or no value when order is no permutation of
//                       the axes
//   slice(axis, start, count, step)
//                       the positions start, start + step, ... of count
//                       positions of one axis, or no value when they do not
//                       fit or when step is zero
//   select(axis, position)
//                       the view of one position of an axis, of one rank
//                       less, or no value past the size
//   broadcast_to(sizes) the view of the new sizes with the rule of numpy:
//                       each axis of this view meets the axis at the same
//                       place from the end, a size of one becomes any size
//                       with a stride of zero, and each new leading axis has
//                       a stride of zero.  No value when an axis does not
//                       meet that rule.  The element of the result is const
//   reshape(sizes)      the view of the same elements in the same row-major
//                       order with the new sizes, or a ReshapeError
//   ranked<R>()         the view of the static rank R of a view of a dynamic
//                       rank, or no value when its rank is not R
// A view of a static rank converts to a view of a dynamic rank, and a view of
// T converts to a view of T const.
//
// Rule of reshape
// The rule is the rule of computeStride of PyTorch.  The walk reads the axes
// of this view from the last axis, in groups.  A group is a run of axes in
// which each axis with a size above one has the stride of the axis after it
// times the size of that axis.  The new sizes take the groups from the last
// axis, and each group of new axes must hold the same count of elements as
// its group of old axes.  The new strides of a group then come from the
// stride of its last old axis.  When the count of the elements is zero, the
// strides are the strides of the row-major order of the new sizes.  The rule
// gives a view exactly when the offsets of the elements in row-major order
// are the offsets of a strided view of the new sizes.  The test file holds
// that proof as a property test with a naive oracle.
//
// Unique view
//   mint_strided_view_mut(run, sizes, strides, offset)
//                       the StridedViewMut<T, Rank, Brand> of the elements of
//                       the ViewMut run of a frame (foundation/core/Frame.h),
//                       or no value.  The mint consumes run.  It makes the
//                       checks of mint_strided_view, and it refuses a view in
//                       which two indexes can name one element: it sorts the
//                       axes of a size above one by stride, and each stride
//                       must be larger than the span of the axes before it
// A unique view is the one writer of its elements, and it does not copy.  It
// has the reads of a view, the read view() of const elements, and a transpose
// of a static rank.  The doors that borrow it for one call write through it:
// the walk and the scope below, and the pointwise walk of
// foundation/core/Pointwise.h.
//   erase_brand(std::move(unique))
//                       the unique view of the same elements on the erased
//                       identity DefaultBrand (foundation/Brand.h), for a
//                       fixed kernel ABI that cannot name the brand of a
//                       frame.  The door consumes unique, so the erased view
//                       stays the one writer
//   split_at(std::move(unique), axis, offset)
//                       the unique views of the positions [0, offset) and
//                       [offset, size) of one axis of a static rank, with
//                       the brand of unique, or no value past the size.  The
//                       door consumes unique, so the two parts are the
//                       writers of its elements, and they share none
//   split_by<Parts>(std::move(unique), axis, rule)
//                       the Parts unique views of the positions of one axis
//                       at the cuts of rule (CutRule of
//                       foundation/core/Region.h), with no check: the door
//                       clamps each cut, so the parts cover the axis with no
//                       gap and no overlap.  split_by<Parts>(view, axis,
//                       rule) cuts a view the same way
//   reborrow(std::move(unique), body)
//                       calls body with a unique view of the elements of
//                       unique, with its layout and brand, and gives unique
//                       back after the body.  The body can consume the lent
//                       view, such as with split_at, and its result holds no
//                       part of it
//
// Walk
//   walk(body, views...)
//                       calls body(element, ...) one time for each index of
//                       the sizes, with the element at that index of each
//                       view.  The views must have equal sizes, else the walk
//                       gives ShapeMismatch and calls body for no index
//   walk(body, unique, views...)
//                       the same walk with the elements of the unique view
//                       first.  The walk borrows unique for the call, and
//                       body writes its elements
// The order of the walk is the row-major order of the logical sizes: the last
// axis changes first.  The order does not depend on the strides, on the
// target or on the path that the walk takes, so a body that reduces the
// elements adds them in one stated order on each target.  The walk drops each
// axis of size one, and it merges two neighbor axes when the outer stride of
// each view is the inner stride times the inner size.  Such a merge keeps the
// row-major order.  When each view then has a stride of one on the last axis,
// the inner loop reads consecutive elements, and the optimizer can make it a
// vector loop.  When the first view has a stride of one there, such as the
// output of a kernel with a stepped input, the inner loop writes consecutive
// elements.  When each other view has a stride of less than a cache line
// there, the loop knows which of them have a stride of one, so it reads them
// as consecutive elements too, and steps only over the elements of the
// others.
//
// Scope
//   mint_strided_scope(view, body)
//                       calls body with the BrandedStridedView of view, with
//                       the fresh brand of the instance of the mint, and
//                       gives the result of body
//   mint_strided_scope(unique, body)
//                       the same scope over the elements of the unique view.
//                       The mint borrows unique for the call.  The result of
//                       body borrows only from calls (BorrowsOnlyFromCalls of
//                       foundation/core/Choice.h), so the result holds no
//                       writer of the elements
//   BrandedStridedView<T, Rank, Brand>
//                       the view of one scope.  Its sizes never change, so an
//                       index that it proves stays below its sizes
//   StridedIndex<Rank, Brand>
//                       the coordinates of an index below the sizes of the
//                       view of Brand.  An index holds coordinates, and not an
//                       offset, so one index reads each parallel view
// The operations of a branded strided view:
//   view()              the plain view of const elements, with no brand.  It
//                       reads, and it writes nothing
//   rank(), sizes()
//   index(coordinates)  Option<StridedIndex<Rank, Brand>>: one compare for
//                       each axis
//   indices()           each StridedIndex<Rank, Brand>, in the row-major order
//                       of the walk
//   at(index)           the element at a StridedIndex<Rank, Brand>, with no
//                       check: rank() products and sums
//   parallel(other)     Option<BrandedStridedView<U, Rank, Brand>>: the view
//                       other with the brand of the scope when its sizes are
//                       the same.  Each index of the scope then reads each
//                       parallel view with no check
// The walk over the views of a scope:
//   walk(body, first, rest...)
//                       the walk over branded views of one brand, with the
//                       plan and the loops of the walk.  The brand proves the
//                       sizes equal, so the walk has no compare and gives no
//                       error
// An index is for a read at a position that the body picks.  A loop over
// indices() reads each element with at(), and the cost of each read is rank()
// products for each view, with no vector lane.  A pass over each element of
// the views takes walk, which reads each row with one step for each view.
// The result of the body must not hold the brand, as for mint_branded_scope
// of foundation/core/Branded.h.  The brand is a scope brand, so the rule
// brand-escape of the quarantine plugin refuses an object of static or
// thread storage duration that holds it.
//
// Transfer
//   A StridedView refers to its elements as a reference does (refers of
//   foundation/Transfer.h).  So a StridedView<T const, Rank> moves to another
//   thread and two threads read it when T is Shareable.  A StridedView<T, Rank>
//   that is not const moves to another thread only when two threads can write
//   a T, because a const view gives a transpose and a permute of T, and each
//   of them writes.  A body that only reads takes the view of const T.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Branded.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/ScopeMint.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

// The largest rank of a strided view: the largest rank of a tensor that the
// record path holds.
inline constexpr std::size_t max_strided_rank = 8;

// The rank of a strided view whose rank is a value and not a part of its type.
inline constexpr std::size_t dynamic_rank = ~std::size_t{0};

// The largest count of the elements of a strided view, and the largest size
// of one axis.  A count at most this bound has a signed difference, and a sum
// of two such counts does not wrap.
inline constexpr std::size_t max_strided_count = static_cast<std::size_t>(__PTRDIFF_MAX__);

// A rank that a strided view can carry.
template <std::size_t Rank>
concept StridedRank = Rank == dynamic_rank || Rank <= max_strided_rank;

template <class T, std::size_t Rank = dynamic_rank>
    requires ViewElement<T> && StridedRank<Rank>
class StridedView;

template <std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires StridedRank<Rank>
class StridedIndex;

template <class T, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires ViewElement<T> && StridedRank<Rank>
class BrandedStridedView;

// The error of a walk over views whose sizes differ.
struct ShapeMismatch final {};

// The error of a reshape.
enum class ReshapeError : std::uint8_t {
    // The new sizes hold a different count of elements, or a count past
    // max_strided_count.
    CountMismatch,
    // The strides of the view give no strides for the new sizes.
    NotAView,
    // The new sizes have more than max_strided_rank axes.
    RankPastLimit,
};

namespace detail {

// The sizes and the strides of a view of a static rank.  A view of rank zero
// keeps one lane of each that no axis reads.
template <std::size_t Rank>
struct StridedLanes {
    static constexpr std::size_t capacity = Rank == 0 ? 1 : Rank;
    std::size_t sizes[capacity]{};
    std::size_t strides[capacity]{};

    [[nodiscard]] static constexpr std::size_t rank() noexcept { return Rank; }
    [[nodiscard]] static constexpr StridedLanes of_rank(std::size_t /*rank*/) noexcept { return StridedLanes{}; }
};

// The sizes and the strides of a view of a dynamic rank, and the rank.
template <>
struct StridedLanes<dynamic_rank> {
    static constexpr std::size_t capacity = max_strided_rank;
    std::size_t sizes[capacity]{};
    std::size_t strides[capacity]{};
    std::size_t rank_ = 0;

    // The rank, which each door bounds by max_strided_rank.  The assume
    // reads a local copy, so the view stays in registers.
    [[nodiscard]] constexpr std::size_t rank() const noexcept {
        std::size_t const rank = rank_;
        [[assume(rank <= max_strided_rank)]];
        return rank;
    }
    [[nodiscard]] static constexpr StridedLanes of_rank(std::size_t rank) noexcept {
        StridedLanes lanes{};
        lanes.rank_ = rank;
        return lanes;
    }
};

// The coordinates of an index of a static rank.
template <std::size_t Rank>
struct StridedCoordinates {
    static constexpr std::size_t capacity = Rank == 0 ? 1 : Rank;
    std::size_t values[capacity]{};

    [[nodiscard]] static constexpr std::size_t rank() noexcept { return Rank; }
    [[nodiscard]] static constexpr StridedCoordinates of_rank(std::size_t /*rank*/) noexcept {
        return StridedCoordinates{};
    }
};

// The coordinates of an index of a dynamic rank, and the rank.
template <>
struct StridedCoordinates<dynamic_rank> {
    static constexpr std::size_t capacity = max_strided_rank;
    std::size_t values[capacity]{};
    std::size_t rank_ = 0;

    [[nodiscard]] constexpr std::size_t rank() const noexcept {
        std::size_t const rank = rank_;
        [[assume(rank <= max_strided_rank)]];
        return rank;
    }
    [[nodiscard]] static constexpr StridedCoordinates of_rank(std::size_t rank) noexcept {
        StridedCoordinates coordinates{};
        coordinates.rank_ = rank;
        return coordinates;
    }
};

// The axis of a view of a static rank is an Index<Rank>, and the axis of a
// view of a dynamic rank is a number.  A view of rank zero has no axis.  The
// constraint of each operation that takes an axis refuses rank zero, so the
// type Index<1> of its parameter there is never read.
template <std::size_t Rank>
struct strided_axis {
    using type = Index<Rank>;
};
template <>
struct strided_axis<0> {
    using type = Index<1>;
};
template <>
struct strided_axis<dynamic_rank> {
    using type = std::size_t;
};
template <std::size_t Rank>
using strided_axis_t = typename strided_axis<Rank>::type;

// The rank of a view whose sizes come in a View of the extent Extent.
template <std::size_t Extent>
inline constexpr std::size_t rank_of_extent = Extent == dynamic_extent ? dynamic_rank : Extent;

// The rank of a view of one rank less.
template <std::size_t Rank>
inline constexpr std::size_t rank_below = Rank == dynamic_rank ? dynamic_rank : Rank - 1;

// Writes the value of a checked word into out and gives true, or gives false
// when the check gave no value.
[[nodiscard]] constexpr bool take_word_(Option<std::size_t> checked, std::size_t& out) noexcept {
    return static_cast<Option<std::size_t>&&>(checked).match(
        [&out](std::size_t value) noexcept {
            out = value;
            return true;
        },
        [] noexcept { return false; });
}

// The count of the elements of lanes: the product of the sizes, or no value
// when a size or the product is past max_strided_count.  A size of zero gives
// zero, also when the other sizes are large.  O(rank).
template <class Lanes>
[[nodiscard]] constexpr Option<std::size_t> checked_count_(Lanes const& lanes) noexcept {
    bool is_empty = false;
    for (std::size_t axis = 0; axis < lanes.rank(); ++axis) {
        std::size_t const size = lanes.sizes[axis];
        if (size > max_strided_count) return Option<std::size_t>{none};
        is_empty = is_empty || size == 0;
    }
    if (is_empty) return Option<std::size_t>::some(std::size_t{0});
    std::size_t count = 1;
    for (std::size_t axis = 0; axis < lanes.rank(); ++axis) {
        if (!take_word_(checked_mul(count, lanes.sizes[axis]), count) || count > max_strided_count) {
            return Option<std::size_t>{none};
        }
    }
    return Option<std::size_t>::some(count);
}

// The highest offset of an element of lanes from the element at the zero
// index, for lanes that hold an element, or no value when the sum is past
// max_strided_count.  O(rank).
template <class Lanes>
[[nodiscard]] constexpr Option<std::size_t> checked_span_(Lanes const& lanes) noexcept {
    std::size_t span = 0;
    for (std::size_t axis = 0; axis < lanes.rank(); ++axis) {
        std::size_t reach = 0;
        if (!take_word_(checked_mul(lanes.sizes[axis] - 1, lanes.strides[axis]), reach)
            || !take_word_(checked_add(span, reach), span) || span > max_strided_count) {
            return Option<std::size_t>{none};
        }
    }
    return Option<std::size_t>::some(span);
}

// True when the old axis before old_axis starts a new group of a reshape:
// its size is above one, and its stride is not the count of the elements of
// the group times the stride of the group.  A product that wraps is no
// stride of a view, so it starts a group too.
template <class Lanes>
[[nodiscard]] constexpr bool starts_reshape_group_(Lanes const& lanes, std::size_t old_axis, std::size_t group_count,
                                                   std::size_t group_stride) noexcept {
    if (lanes.sizes[old_axis - 1] == 1) return false;
    std::size_t contiguous = 0;
    return !take_word_(checked_mul(group_count, group_stride), contiguous) || lanes.strides[old_axis - 1] != contiguous;
}

// The strides of the row-major order of the sizes of lanes, with a size of
// zero read as one, as the reshape of an empty view gives them.  The product
// of the sizes is at most max_strided_count, so no product wraps.  O(rank).
template <class Lanes>
constexpr void write_row_major_strides_(Lanes& lanes) noexcept {
    std::size_t stride = 1;
    for (std::size_t axis = lanes.rank(); axis-- > 0;) {
        lanes.strides[axis] = stride;
        std::size_t const size = lanes.sizes[axis];
        stride *= size == 0 ? 1 : size;
    }
}

// True when the two lanes have one rank and the same size on each axis.
template <class Lanes>
[[nodiscard]] constexpr bool same_sizes_(Lanes const& left, Lanes const& right) noexcept {
    if (left.rank() != right.rank()) return false;
    for (std::size_t axis = 0; axis < left.rank(); ++axis) {
        if (left.sizes[axis] != right.sizes[axis]) return false;
    }
    return true;
}

// The two readers of the parts of a strided view, for the walks, the scope
// and the kernels of the base layer: the element at the zero index, and the
// lanes.  A reader takes a view that a mint made, so it makes no view.  Only
// the two mints and the operations of a view make a view, through the private
// constructors (the doors of the parts below).  The rule owners keeps each
// caller outside the base out of detail.  The element pointer is a part of
// the view (gives_part).
template <class T, std::size_t Rank>
[[= ::foundation::transfer::gives_part<0>{}]] [[nodiscard]] constexpr T*
    strided_first_of_(StridedView<T, Rank> const& view) noexcept;
template <class T, std::size_t Rank>
[[nodiscard]] constexpr StridedLanes<Rank> const& strided_lanes_of_(StridedView<T, Rank> const& view) noexcept;

template <std::size_t Rank, ::foundation::brand::IsBrand Brand>
class StridedIndexRange;
template <std::size_t Rank, ::foundation::brand::IsBrand Brand>
class StridedIndexCursor;

// The end of a loop over the indexes of a branded strided view.  A cursor
// compares equal to it when no index remains.
struct StridedIndexEnd final {};

}  // namespace detail

template <class T, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires ViewElement<T> && (!std::is_const_v<T>) && StridedRank<Rank>
class StridedViewMut;

namespace detail {

// Whether a view that an operation of a view makes names an element.
enum class StridedContents : std::uint8_t {
    // The view names no element.
    Empty,
    // The view names one element or more.
    Filled,
};

// The plain view of the elements of a unique view, which writes them.  Only
// the doors of the base that borrow the unique view for one call read it, so
// the plain view is a part of the one writer.  A const unique view writes
// nothing, so the reader does not take one.
template <class T, std::size_t Rank, class Brand>
[[nodiscard]] constexpr StridedView<T, Rank> writable_view_of_(StridedViewMut<T, Rank, Brand>& view) noexcept;

// The plain view of the elements of a branded strided view, with the element
// type of the branded view.  Only the walk over the branded views of one
// scope reads it, for the call, so the plain view is a part of the branded
// view of the scope.
template <class T, std::size_t Rank, class Brand>
[[nodiscard]] constexpr StridedView<T, Rank> writable_view_of_(BrandedStridedView<T, Rank, Brand> const& view) noexcept;

}  // namespace detail

// The arguments of mint_strided_view: sizes and strides of std::size_t, with
// one fixed extent at most max_strided_rank when the two have fixed extents.
template <class S, std::size_t SizesExtent, class D, std::size_t StridesExtent>
concept CanMintStridedView =
    std::same_as<std::remove_const_t<S>, std::size_t> && std::same_as<std::remove_const_t<D>, std::size_t>
    && (SizesExtent == dynamic_extent || SizesExtent <= max_strided_rank)
    && (StridesExtent == dynamic_extent || StridesExtent <= max_strided_rank)
    && (SizesExtent == dynamic_extent || StridesExtent == dynamic_extent || SizesExtent == StridesExtent);

namespace detail {

// The rank of the view of mint_strided_view: the fixed extent of sizes or of
// strides, or a dynamic rank.
template <std::size_t SizesExtent, std::size_t StridesExtent>
inline constexpr std::size_t minted_rank = SizesExtent != dynamic_extent ? SizesExtent : rank_of_extent<StridesExtent>;

}  // namespace detail

// Doors of the parts
//   A view and a unique view of raw parts check nothing, so their
//   constructors from parts are private.  The friends that make a view are
//   the two mints below, which check the parts, detail::erased_view_mut_, the
//   body of erase_brand, which takes the parts of a unique view,
//   detail::split_view_mut_, the body of split_at, which cuts the parts of a
//   unique view, and the views themselves, whose operations keep the
//   invariant.  A reader of the parts of a view makes no view.  The friends
//   are declared here, with the mints, so no header outside this one names
//   them.
template <class T, std::size_t RunExtent, class S, std::size_t SizesExtent, class D, std::size_t StridesExtent>
    requires CanMintStridedView<S, SizesExtent, D, StridesExtent>
[[nodiscard]] constexpr Option<StridedView<T, detail::minted_rank<SizesExtent, StridesExtent>>>
mint_strided_view(View<T, RunExtent> run, View<S, SizesExtent> sizes, View<D, StridesExtent> strides,
                  std::size_t offset) noexcept;

template <class T, class Brand, std::size_t RunExtent, class S, std::size_t SizesExtent, class D,
          std::size_t StridesExtent>
    requires CanMintStridedView<S, SizesExtent, D, StridesExtent>
[[nodiscard]] constexpr Option<StridedViewMut<T, detail::minted_rank<SizesExtent, StridesExtent>, Brand>>
mint_strided_view_mut(ViewMut<T, Brand, RunExtent> run, View<S, SizesExtent> sizes, View<D, StridesExtent> strides,
                      std::size_t offset) noexcept;

// The split of a unique view on one axis (the definition below).
template <class T, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires(Rank != dynamic_rank && Rank > 0)
[[nodiscard]] constexpr Option<Record<StridedViewMut<T, Rank, Brand>, StridedViewMut<T, Rank, Brand>>>
split_at(StridedViewMut<T, Rank, Brand>&& whole, detail::strided_axis_t<Rank> axis, std::size_t offset) noexcept;

namespace detail {

// The view of the positions [begin, end) of one axis of view, for begin <=
// end <= the size of the axis, with no check: the part of split_by below,
// which is its one caller (the definition below).
template <class T, std::size_t Rank>
[[nodiscard]] constexpr StridedView<T, Rank> strided_part_(StridedView<T, Rank> const& view, strided_axis_t<Rank> axis,
                                                           std::size_t begin, std::size_t end) noexcept;

// The Parts unique views of the positions of one axis at the cuts of a rule:
// the body of split_by of a unique view below, which is its one caller (the
// definition below).
template <std::size_t Parts, class T, std::size_t Rank, class Brand, class Rule>
[[nodiscard]] constexpr auto split_view_mut_by_(StridedViewMut<T, Rank, Brand>&& whole, strided_axis_t<Rank> axis,
                                                Rule const& rule) noexcept;

// The unique view of the same elements on DefaultBrand: the body of
// erase_brand below, which is its one caller (the definition below).
template <class T, std::size_t Rank, class Brand>
[[nodiscard]] constexpr auto erased_view_mut_(StridedViewMut<T, Rank, Brand>&& view) noexcept;

// The two parts of a unique view on one axis, or no value past the size: the
// body of split_at below, which is its one caller (the definition below).
template <class T, std::size_t Rank, class Brand>
[[nodiscard]] constexpr auto split_view_mut_(StridedViewMut<T, Rank, Brand>&& whole, strided_axis_t<Rank> axis,
                                             std::size_t offset) noexcept;

// The unique view of the same elements with the brand of the parent, which
// the reborrow below lends to its body while its frame holds the parent.  The
// reborrow is its one caller (the definition below).
template <class T, std::size_t Rank, class Brand>
[[nodiscard]] constexpr StridedViewMut<T, Rank, Brand> lent_view_mut_(StridedViewMut<T, Rank, Brand>& held) noexcept;

// The doors of a frame that keeps a unique view and lends a part of it to one
// body at a time, such as the runner of a loop of cuts of
// fixy/concurrent/Spawn.h (the definitions below).  The key of a frame door
// gates each one.  take_view_for_frame_ gives the plain view of whole, which
// whole gives up, so the frame is its one holder.  frame_part_mut_ gives the
// unique view of the positions [begin, end) of one axis of such a plain view,
// for begin <= end <= the size of the axis, with no check: the frame lends
// parts of positions that no other part holds, so no two lent parts share an
// element.
template <class T, std::size_t Rank, class Brand>
[[nodiscard]] constexpr StridedView<T, Rank> take_view_for_frame_(FrameKey const& key,
                                                                  StridedViewMut<T, Rank, Brand>&& whole) noexcept;
template <class Brand, class T, std::size_t Rank>
[[nodiscard]] constexpr StridedViewMut<T, Rank, Brand>
frame_part_mut_(FrameKey const& key, StridedView<T, Rank> const& view, strided_axis_t<Rank> axis, std::size_t begin,
                std::size_t end) noexcept;

}  // namespace detail

template <class T, std::size_t Rank>
    requires ViewElement<T> && StridedRank<Rank>
class[[= ::foundation::transfer::refers{^^T}]] StridedView {
    using Lanes = detail::StridedLanes<Rank>;
    using Axis = detail::strided_axis_t<Rank>;

    // The element at the zero index when the view holds an element, else the
    // first element of the run of the door, which can be null.
    T* first_ = nullptr;
    Lanes lanes_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <class U, std::size_t OtherRank>
        requires ViewElement<U> && StridedRank<OtherRank>
    friend class StridedView;

    template <class U, std::size_t OtherRank, ::foundation::brand::IsBrand OtherBrand>
        requires ViewElement<U> && (!std::is_const_v<U>) && StridedRank<OtherRank>
    friend class StridedViewMut;

    // Gives up the elements.  A view with an axis then has no element, and a
    // view of rank 0 names none.
    constexpr void give_up_() noexcept {
        first_ = nullptr;
        if constexpr (Rank == dynamic_rank) {
            lanes_.rank_ = 1;
        }
        if constexpr (Rank != 0) {
            lanes_.sizes[0] = 0;
        }
    }

    template <class U, std::size_t RunExtent, class S, std::size_t SizesExtent, class D, std::size_t StridesExtent>
        requires CanMintStridedView<S, SizesExtent, D, StridesExtent>
    friend constexpr Option<StridedView<U, detail::minted_rank<SizesExtent, StridesExtent>>>
    core::mint_strided_view(View<U, RunExtent> run, View<S, SizesExtent> sizes, View<D, StridesExtent> strides,
                            std::size_t offset) noexcept;

    template <class U, std::size_t OtherRank>
    friend constexpr U* detail::strided_first_of_(StridedView<U, OtherRank> const& view) noexcept;
    template <class U, std::size_t OtherRank>
    friend constexpr detail::StridedLanes<OtherRank> const&
    detail::strided_lanes_of_(StridedView<U, OtherRank> const& view) noexcept;

    template <class U, std::size_t OtherRank>
    friend constexpr StridedView<U, OtherRank> detail::strided_part_(StridedView<U, OtherRank> const& view,
                                                                     detail::strided_axis_t<OtherRank> axis,
                                                                     std::size_t begin, std::size_t end) noexcept;

    // The view of the lanes with the element at the zero index at first, with
    // no check (the doors of the parts).
    constexpr StridedView(T* first, Lanes const& lanes) noexcept : first_{first}, lanes_{lanes} {}

    // The number of an axis.  An Index<Rank> proves its bound.
    [[nodiscard]] static constexpr std::size_t axis_number_(Axis axis) noexcept {
        if constexpr (Rank == dynamic_rank) {
            return axis;
        } else {
            return axis.raw();
        }
    }

    // True when the axis is below the rank.  A static axis proves it.
    [[nodiscard]] constexpr bool holds_axis_(Axis axis) const noexcept {
        if constexpr (Rank == dynamic_rank) {
            return axis < lanes_.rank();
        } else {
            return true;
        }
    }

    // True when an axis has no position, so the view names no element.
    // O(rank) compares.
    [[nodiscard]] constexpr bool has_no_element_() const noexcept {
        for (std::size_t axis = 0; axis < rank(); ++axis) {
            if (lanes_.sizes[axis] == 0) return true;
        }
        return false;
    }

    // The view of the lanes with the element at the zero index moved by
    // shift elements.  The caller tells if the new view names an element: a
    // view with no element keeps first_, so no address past the run is made.
    // The lanes come from an operation that keeps the count at most the count
    // of this view, so they need no check.
    template <class U, std::size_t OtherRank>
    [[nodiscard]] constexpr StridedView<U, OtherRank> rebuilt_(detail::StridedLanes<OtherRank> const& lanes,
                                                               std::size_t shift,
                                                               detail::StridedContents contents) const noexcept {
        U* const first = contents == detail::StridedContents::Empty ? first_ : first_ + shift;
        return StridedView<U, OtherRank>{first, lanes};
    }

    // The view of the positions [begin, end) of the axis, for begin <= end <=
    // the size of the axis, with no check: a part of a split.  The indexes of
    // the part are indexes of this view, so the part keeps the invariant.  A
    // part names an element only when it holds a position and this view names
    // one, so no address past the run is made.  O(rank).
    [[nodiscard]] constexpr StridedView part_of_(Axis axis, std::size_t begin, std::size_t end) const noexcept {
        std::size_t const number = axis_number_(axis);
        Lanes lanes = lanes_;
        lanes.sizes[number] = end - begin;
        detail::StridedContents const contents =
            begin == end || has_no_element_() ? detail::StridedContents::Empty : detail::StridedContents::Filled;
        return rebuilt_<T, Rank>(lanes, begin * lanes_.strides[number], contents);
    }

    // The view with the axes first and second in place of each other.
    [[nodiscard]] constexpr StridedView transposed_(std::size_t first, std::size_t second) const noexcept {
        Lanes lanes = lanes_;
        lanes.sizes[first] = lanes_.sizes[second];
        lanes.strides[first] = lanes_.strides[second];
        lanes.sizes[second] = lanes_.sizes[first];
        lanes.strides[second] = lanes_.strides[first];
        return StridedView{first_, lanes};
    }

public:
    using element_type = T;
    static constexpr std::size_t static_rank = Rank;

    // Adds a const to the element, or drops the static rank, or both.
    template <class U, std::size_t OtherRank>
        requires std::same_as<std::remove_const_t<U>, std::remove_const_t<T>>
              && (std::is_const_v<T> || !std::is_const_v<U>)
              && (Rank == OtherRank || (Rank == dynamic_rank && OtherRank != dynamic_rank))
              && (!std::same_as<U, T> || Rank != OtherRank)
    constexpr StridedView(StridedView<U, OtherRank> const& other) noexcept : first_{other.first_} {
        detail::StridedLanes<OtherRank> const& lanes = other.lanes_;
        lanes_ = Lanes::of_rank(lanes.rank());
        for (std::size_t axis = 0; axis < lanes.rank(); ++axis) {
            lanes_.sizes[axis] = lanes.sizes[axis];
            lanes_.strides[axis] = lanes.strides[axis];
        }
    }

    [[nodiscard]] constexpr std::size_t rank() const noexcept { return lanes_.rank(); }

    // The product of the sizes, which the invariant bounds.  O(rank).
    [[nodiscard]] constexpr std::size_t count() const noexcept {
        std::size_t count = 1;
        for (std::size_t axis = 0; axis < rank(); ++axis) {
            count *= lanes_.sizes[axis];
        }
        [[assume(count <= max_strided_count)]];
        return count;
    }

    // The sizes and the strides, rank() elements each: the first rank() lanes
    // of the C array of each.  The View borrows this view, so a View of a
    // temporary view is refused.  rank() is at most the capacity of the lanes,
    // which each door bounds, so the optimizer removes the test of the window.
    [[nodiscard]] constexpr View<std::size_t const> sizes() const& noexcept {
        return detail::view_of_array_(lanes_.sizes).window(0, rank()).expect("the rank fits the lanes");
    }
    void sizes() const&& = delete("the sizes of a temporary view dangle at the end of the full expression");
    [[nodiscard]] constexpr View<std::size_t const> strides() const& noexcept {
        return detail::view_of_array_(lanes_.strides).window(0, rank()).expect("the rank fits the lanes");
    }
    void strides() const&& = delete("the strides of a temporary view dangle at the end of the full expression");

    // The size and the stride of an axis of a static rank.
    [[nodiscard]] constexpr std::size_t size(Axis axis) const noexcept
        requires(Rank != dynamic_rank && Rank > 0)
    {
        return lanes_.sizes[axis.raw()];
    }
    [[nodiscard]] constexpr std::size_t stride(Axis axis) const noexcept
        requires(Rank != dynamic_rank && Rank > 0)
    {
        return lanes_.strides[axis.raw()];
    }

    // True when each axis with a size above one has the stride of the
    // row-major order of the sizes.  A view with no element is dense.  The
    // walk reads such a view as one run.  O(rank).
    [[nodiscard]] constexpr bool is_dense() const noexcept {
        if (count() == 0) return true;
        std::size_t expected = 1;
        for (std::size_t axis = rank(); axis-- > 0;) {
            std::size_t const size = lanes_.sizes[axis];
            if (size == 1) continue;
            if (lanes_.strides[axis] != expected) return false;
            expected *= size;
        }
        return true;
    }

    // The view with the axes first and second in place of each other.  The
    // type of a static axis proves it below the rank.
    [[nodiscard]] constexpr StridedView transpose(Axis first, Axis second) const noexcept
        requires(Rank != dynamic_rank && Rank > 0)
    {
        return transposed_(first.raw(), second.raw());
    }

    // The same for a dynamic rank, or no value when an axis is at or past the
    // rank.  Each member that gives an Option or a Result of a view deduces
    // its return type, so the Option is named only where this class is
    // complete.
    [[nodiscard]] constexpr auto transpose(std::size_t first, std::size_t second) const noexcept
        requires(Rank == dynamic_rank)
    {
        using Transposed = Option<StridedView>;
        if (first >= rank() || second >= rank()) return Transposed{none};
        return Transposed::some(transposed_(first, second));
    }

    // The view whose axis i is the axis order[i] of this view, or no value
    // when order does not name each axis exactly one time.  A View of a fixed
    // extent other than a static rank does not compile.  O(rank).
    template <class S, std::size_t Extent>
        requires std::same_as<std::remove_const_t<S>, std::size_t>
              && (Extent == dynamic_extent || Rank == dynamic_rank || Extent == Rank)
    [[nodiscard]] constexpr auto permute(View<S, Extent> order) const noexcept {
        using Permuted = Option<StridedView>;
        if (order.size() != rank()) return Permuted{none};
        Lanes lanes = lanes_;
        std::uint32_t seen = 0;
        std::size_t position = 0;
        for (std::size_t const axis : order) {
            if (axis >= rank() || (seen & (std::uint32_t{1} << axis)) != 0) return Permuted{none};
            seen |= std::uint32_t{1} << axis;
            lanes.sizes[position] = lanes_.sizes[axis];
            lanes.strides[position] = lanes_.strides[axis];
            ++position;
        }
        return Permuted::some(StridedView{first_, lanes});
    }

    // The positions start, start + step, ... of the axis, as many as the
    // count of positions, or no value when step is zero or when the last
    // position is at or past the size.  A count of zero fits at each start up
    // to the size.  O(rank).
    [[nodiscard]] constexpr auto slice(Axis axis, std::size_t start, ElementCount positions,
                                       std::size_t step = 1) const noexcept
        requires(Rank != 0)
    {
        using Sliced = Option<StridedView>;
        if (!holds_axis_(axis) || step == 0) return Sliced{none};
        std::size_t const number = axis_number_(axis);
        std::size_t const size = lanes_.sizes[number];
        std::size_t const count = positions.raw();
        if (count == 0) {
            if (start > size) return Sliced{none};
        } else {
            // The last position, start + (count - 1) * step, must be below the
            // size.
            std::size_t reach = 0;
            if (start >= size || !detail::take_word_(checked_mul(count - 1, step), reach) || reach > size - 1 - start) {
                return Sliced{none};
            }
        }
        Lanes lanes = lanes_;
        lanes.sizes[number] = count;
        // A step past the second position never reaches the stride product,
        // so an axis of one position keeps its stride.  The other products are
        // at most the span of the view.
        if (count > 1) lanes.strides[number] = lanes_.strides[number] * step;
        detail::StridedContents const contents =
            count == 0 || has_no_element_() ? detail::StridedContents::Empty : detail::StridedContents::Filled;
        return Sliced::some(rebuilt_<T, Rank>(lanes, start * lanes_.strides[number], contents));
    }

    // The view of one position of the axis, of one rank less, or no value
    // when the position is at or past the size.  O(rank).
    [[nodiscard]] constexpr auto select(Axis axis, std::size_t position) const noexcept
        requires(Rank != 0)
    {
        using Selected = Option<StridedView<T, detail::rank_below<Rank>>>;
        if (!holds_axis_(axis)) return Selected{none};
        std::size_t const number = axis_number_(axis);
        if (position >= lanes_.sizes[number]) return Selected{none};
        auto lanes = detail::StridedLanes<detail::rank_below<Rank>>::of_rank(rank() - 1);
        std::size_t target = 0;
        for (std::size_t source = 0; source < rank(); ++source) {
            if (source == number) continue;
            lanes.sizes[target] = lanes_.sizes[source];
            lanes.strides[target] = lanes_.strides[source];
            ++target;
        }
        // The position is below the size of its axis, so the view keeps an
        // element when this view has one.
        detail::StridedContents const contents =
            has_no_element_() ? detail::StridedContents::Empty : detail::StridedContents::Filled;
        return Selected::some(
            rebuilt_<T, detail::rank_below<Rank>>(lanes, position * lanes_.strides[number], contents));
    }

    // The view of the sizes, by the rule of broadcast of numpy, or no value
    // when an axis does not meet the rule, when sizes has fewer axes than this
    // view or more than max_strided_rank, or when the count is past
    // max_strided_count.  Two indexes of the result can read one element, so
    // the element is const.  A View of a fixed extent below a static rank
    // does not compile.  O(rank).
    template <class S, std::size_t Extent>
        requires std::same_as<std::remove_const_t<S>, std::size_t>
              && (Extent == dynamic_extent || (Extent <= max_strided_rank && (Rank == dynamic_rank || Extent >= Rank)))
    [[nodiscard]] constexpr auto broadcast_to(View<S, Extent> sizes) const noexcept {
        constexpr std::size_t target_rank = detail::rank_of_extent<Extent>;
        using Broadcast = Option<StridedView<T const, target_rank>>;
        std::size_t const new_rank = sizes.size();
        if (new_rank > max_strided_rank || new_rank < rank()) return Broadcast{none};
        auto lanes = detail::StridedLanes<target_rank>::of_rank(new_rank);
        std::size_t const lead = new_rank - rank();
        std::size_t axis = 0;
        for (std::size_t const size : sizes) {
            lanes.sizes[axis] = size;
            if (axis >= lead) {
                std::size_t const source = axis - lead;
                std::size_t const old_size = lanes_.sizes[source];
                if (old_size == size) {
                    lanes.strides[axis] = lanes_.strides[source];
                } else if (old_size != 1) {
                    return Broadcast{none};
                }
            }
            ++axis;
        }
        if (detail::checked_count_(lanes).is_none()) return Broadcast{none};
        return Broadcast::some(StridedView<T const, target_rank>{first_, lanes});
    }

    // The view of the same elements in the same row-major order with the new
    // sizes, by the rule of reshape.  The error is CountMismatch when the
    // counts differ, NotAView when the strides give no view, and
    // RankPastLimit when sizes has more than max_strided_rank axes.  O(rank +
    // the new rank).
    template <class S, std::size_t Extent>
        requires std::same_as<std::remove_const_t<S>, std::size_t>
              && (Extent == dynamic_extent || Extent <= max_strided_rank)
    [[nodiscard]] constexpr auto reshape(View<S, Extent> sizes) const noexcept {
        constexpr std::size_t target_rank = detail::rank_of_extent<Extent>;
        using Reshaped = Result<StridedView<T, target_rank>, ReshapeError>;
        std::size_t const new_rank = sizes.size();
        if (new_rank > max_strided_rank) return Reshaped{err(ReshapeError::RankPastLimit)};
        auto lanes = detail::StridedLanes<target_rank>::of_rank(new_rank);
        std::size_t position = 0;
        for (std::size_t const size : sizes) {
            lanes.sizes[position] = size;
            ++position;
        }
        std::size_t new_count = 0;
        std::size_t const old_count = count();
        if (!detail::take_word_(detail::checked_count_(lanes), new_count) || new_count != old_count) {
            return Reshaped{err(ReshapeError::CountMismatch)};
        }
        if (old_count == 0) {
            detail::write_row_major_strides_(lanes);
            return Reshaped{StridedView<T, target_rank>{first_, lanes}};
        }
        if (rank() == 0) {
            // Each new size is one, so each new stride reads the one element.
            for (std::size_t axis = 0; axis < new_rank; ++axis) {
                lanes.strides[axis] = 1;
            }
            return Reshaped{StridedView<T, target_rank>{first_, lanes}};
        }
        // The groups of the old axes, from the last axis.  view_axis counts
        // the new axes that remain, from the end.
        std::size_t view_axis = new_rank;
        std::size_t base_stride = lanes_.strides[rank() - 1];
        std::size_t old_numel = 1;
        std::size_t new_numel = 1;
        for (std::size_t old_axis = rank(); old_axis-- > 0;) {
            old_numel *= lanes_.sizes[old_axis];
            if (old_axis != 0 && !detail::starts_reshape_group_(lanes_, old_axis, old_numel, base_stride)) continue;
            while (view_axis > 0 && (new_numel < old_numel || lanes.sizes[view_axis - 1] == 1)) {
                if (!detail::take_word_(checked_mul(new_numel, base_stride), lanes.strides[view_axis - 1])) {
                    return Reshaped{err(ReshapeError::NotAView)};
                }
                new_numel *= lanes.sizes[view_axis - 1];
                --view_axis;
            }
            if (new_numel != old_numel) return Reshaped{err(ReshapeError::NotAView)};
            if (old_axis > 0) {
                base_stride = lanes_.strides[old_axis - 1];
                old_numel = 1;
                new_numel = 1;
            }
        }
        if (view_axis != 0) return Reshaped{err(ReshapeError::NotAView)};
        return Reshaped{StridedView<T, target_rank>{first_, lanes}};
    }

    // The view of the static rank R of this view of a dynamic rank, or no
    // value when its rank is not R.
    template <std::size_t R>
        requires(Rank == dynamic_rank && R <= max_strided_rank)
    [[nodiscard]] constexpr auto ranked() const noexcept {
        using Ranked = Option<StridedView<T, R>>;
        if (rank() != R) return Ranked{none};
        detail::StridedLanes<R> lanes{};
        for (std::size_t axis = 0; axis < R; ++axis) {
            lanes.sizes[axis] = lanes_.sizes[axis];
            lanes.strides[axis] = lanes_.strides[axis];
        }
        return Ranked::some(StridedView<T, R>{first_, lanes});
    }
};

namespace detail {

template <class T, std::size_t Rank>
constexpr T* strided_first_of_(StridedView<T, Rank> const& view) noexcept {
    return view.first_;
}

template <class T, std::size_t Rank>
constexpr StridedLanes<Rank> const& strided_lanes_of_(StridedView<T, Rank> const& view) noexcept {
    return view.lanes_;
}

// The highest offset of an element of lanes that hold an element.  The
// invariant of a view bounds it by max_strided_count, so no sum wraps.
template <class Lanes>
[[nodiscard]] constexpr std::size_t span_of_(Lanes const& lanes) noexcept {
    std::size_t span = 0;
    for (std::size_t axis = 0; axis < lanes.rank(); ++axis) {
        span += (lanes.sizes[axis] - 1) * lanes.strides[axis];
    }
    return span;
}

// The bytes from the first element to the last one of lanes that hold an
// element, with the element at the zero index at first.  O(rank).
template <class T, class Lanes>
[[nodiscard]] ByteRange strided_bytes_of_(T const* first, Lanes const& lanes) noexcept {
    return ByteRange{BaseLayerRead{}, first, span_of_(lanes) + 1};
}

}  // namespace detail

// True when the elements of a strided view share a byte with a run, for each
// two element types.  The answer counts each byte from the first element to
// the last one, also a byte that no index names, so it can be true for a view
// and a run that interleave and share no element.  A view of no element shares
// no byte.  O(rank).
template <class Left, std::size_t Rank, class Right, std::size_t RightExtent>
[[nodiscard]] bool shares_bytes(StridedView<Left, Rank> const& left, View<Right, RightExtent> right) noexcept {
    if (left.count() == 0 || right.size() == 0) return false;
    return detail::strided_bytes_of_(detail::strided_first_of_(left), detail::strided_lanes_of_(left))
        .meets(detail::ByteRange{detail::BaseLayerRead{}, first_of_(detail::BaseLayerRead{}, right), right.size()});
}

// True when the elements of two strided views share a byte, for each two
// element types and each two ranks, with the bytes of each view counted as
// the form above counts them.  A view of no element shares no byte.  The two
// views can swap.  O(rank).
template <class Left, std::size_t LeftRank, class Right, std::size_t RightRank>
[[nodiscard]] bool shares_bytes(StridedView<Left, LeftRank> const& left,
                                StridedView<Right, RightRank> const& right) noexcept {
    if (left.count() == 0 || right.count() == 0) return false;
    return detail::strided_bytes_of_(detail::strided_first_of_(left), detail::strided_lanes_of_(left))
        .meets(detail::strided_bytes_of_(detail::strided_first_of_(right), detail::strided_lanes_of_(right)));
}

// ── The door ────────────────────────────────────────────────────────────

// The view of the elements of run with the sizes and the strides, with the
// element at the zero index at the position offset of run, or no value.  The
// mint gives no value when the counts of sizes and strides differ, when the
// rank is past max_strided_rank, when a size or the count is past
// max_strided_count, and, for a view that holds an element, when the element
// at the highest offset lies outside run.  A view with no element does not
// read offset.  The checks use checked arithmetic, so no input wraps.  O(rank).
template <class T, std::size_t RunExtent, class S, std::size_t SizesExtent, class D, std::size_t StridesExtent>
    requires CanMintStridedView<S, SizesExtent, D, StridesExtent>
[[nodiscard]] constexpr Option<StridedView<T, detail::minted_rank<SizesExtent, StridesExtent>>>
mint_strided_view(View<T, RunExtent> run, View<S, SizesExtent> sizes, View<D, StridesExtent> strides,
                  std::size_t offset) noexcept {
    constexpr std::size_t rank = detail::minted_rank<SizesExtent, StridesExtent>;
    using Minted = Option<StridedView<T, rank>>;
    if (sizes.size() != strides.size() || sizes.size() > max_strided_rank) return Minted{none};
    if constexpr (rank != dynamic_rank) {
        if (sizes.size() != rank) return Minted{none};
    }
    auto lanes = detail::StridedLanes<rank>::of_rank(sizes.size());
    std::size_t axis = 0;
    for (std::size_t const size : sizes) {
        lanes.sizes[axis] = size;
        ++axis;
    }
    axis = 0;
    for (std::size_t const stride : strides) {
        lanes.strides[axis] = stride;
        ++axis;
    }
    std::size_t count = 0;
    if (!detail::take_word_(detail::checked_count_(lanes), count)) return Minted{none};
    T* const first = first_of_(detail::BaseLayerRead{}, run);
    if (count == 0) return Minted::some(StridedView<T, rank>{first, lanes});
    std::size_t span = 0;
    std::size_t last = 0;
    if (!detail::take_word_(detail::checked_span_(lanes), span) || !detail::take_word_(checked_add(offset, span), last)
        || last >= run.size()) {
        return Minted{none};
    }
    return Minted::some(StridedView<T, rank>{first + offset, lanes});
}

// ── The unique view ─────────────────────────────────────────────────────

namespace detail {

// True when no two indexes of the lanes name one element.  The test sorts
// the axes of a size above one by stride, and each stride must be larger
// than the span of the axes before it: the highest offset that those axes
// reach.  Then the coordinate of each axis is the quotient of the offset by
// its stride, from the largest stride down, so the offset gives the index.
// The test is sufficient and not necessary: it refuses some layouts that do
// not overlap, such as sizes 3 and 2 with strides 2 and 3.  A stride of zero
// on an axis of a size above one is refused.  The span of a view is at most
// max_strided_count, so no sum wraps.  O(rank^2) for the sort.
template <class Lanes>
[[nodiscard]] constexpr bool has_no_overlap_(Lanes const& lanes) noexcept {
    std::size_t order[Lanes::capacity]{};
    std::size_t kept = 0;
    for (std::size_t axis = 0; axis < lanes.rank(); ++axis) {
        if (lanes.sizes[axis] <= 1) continue;
        std::size_t place = kept;
        while (place > 0 && lanes.strides[order[place - 1]] > lanes.strides[axis]) {
            order[place] = order[place - 1];
            --place;
        }
        order[place] = axis;
        ++kept;
    }
    std::size_t span = 0;
    for (std::size_t position = 0; position < kept; ++position) {
        std::size_t const axis = order[position];
        if (lanes.strides[axis] <= span) return false;
        span += (lanes.sizes[axis] - 1) * lanes.strides[axis];
    }
    return true;
}

}  // namespace detail

// The unique borrow of a strided view of the run of a frame: the run of a
// ViewMut of foundation/core/Region.h.  No two indexes of the view name one
// element, so a write at one index changes no other index.  The brand is the
// brand of the frame, so two unique views of two brands name runs that do not
// overlap (the alias proof in foundation/core/Frame.h).  The erased view of
// erase_brand has the brand DefaultBrand, which proves no such difference.  A
// StridedViewMut does not copy.  A move gives the elements to the target and
// leaves the source with none, and so does each door that takes a unique view
// by rvalue reference.  So a second name of a moved view names no element, and
// the alias proof holds.  The rule use-after-move does not see each such name.
// The source of a static rank keeps its rank, and one of its sizes is 0.  The
// source of a dynamic rank has one axis of no element.  The mint gives no
// unique view of the static rank 0, because a View has no extent 0.  Such a
// view would keep its count of 1 after a move.
//
//   rank(), count(), sizes(), strides(), size(axis), stride(axis), is_dense()
//                       as the StridedView of the same parts gives them
//   view()              the plain StridedView of const elements, with no
//                       brand.  It reads, and it writes nothing
//   transpose(a, b)     of a static rank: consumes the view, and gives the
//                       unique view with the two axes in place of each other
// The writes go through the doors that borrow the unique view for one call:
// walk(body, unique, views...) and mint_strided_scope(unique, body) below,
// and the pointwise walk of foundation/core/Pointwise.h.  A const unique view
// writes nothing, so it gives no writer to a door.  A unique view of a
// different layout of the same run comes from the mint with that layout.  An
// Option of this class reads its members through reflection, because the
// class does not copy, so no member gives an Option of this class.
template <class T, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires ViewElement<T> && (!std::is_const_v<T>) && StridedRank<Rank>
class [[nodiscard]][[= ::foundation::transfer::refers_unique{^^T}]] StridedViewMut final {
    using Axis = detail::strided_axis_t<Rank>;

    // The seal of the view keeps this class from being trivially copyable,
    // so std::bit_cast builds no unique view.
    StridedView<T, Rank> view_;

    template <class U, class OtherBrand, std::size_t RunExtent, class S, std::size_t SizesExtent, class D,
              std::size_t StridesExtent>
        requires CanMintStridedView<S, SizesExtent, D, StridesExtent>
    friend constexpr Option<StridedViewMut<U, detail::minted_rank<SizesExtent, StridesExtent>, OtherBrand>>
    core::mint_strided_view_mut(ViewMut<U, OtherBrand, RunExtent> run, View<S, SizesExtent> sizes,
                                View<D, StridesExtent> strides, std::size_t offset) noexcept;

    template <class U, std::size_t OtherRank, class OtherBrand>
    friend constexpr auto detail::erased_view_mut_(StridedViewMut<U, OtherRank, OtherBrand>&& view) noexcept;

    template <class U, std::size_t OtherRank, class OtherBrand>
    friend constexpr StridedView<U, OtherRank>
    detail::writable_view_of_(StridedViewMut<U, OtherRank, OtherBrand>& view) noexcept;

    template <class U, std::size_t OtherRank, class OtherBrand>
    friend constexpr auto detail::split_view_mut_(StridedViewMut<U, OtherRank, OtherBrand>&& whole,
                                                  detail::strided_axis_t<OtherRank> axis, std::size_t offset) noexcept;

    template <class U, std::size_t OtherRank, class OtherBrand>
    friend constexpr StridedViewMut<U, OtherRank, OtherBrand>
    detail::lent_view_mut_(StridedViewMut<U, OtherRank, OtherBrand>& held) noexcept;

    template <class U, std::size_t OtherRank, class OtherBrand>
    friend constexpr StridedView<U, OtherRank>
    detail::take_view_for_frame_(detail::FrameKey const& key,
                                 StridedViewMut<U, OtherRank, OtherBrand>&& whole) noexcept;

    template <class OtherBrand, class U, std::size_t OtherRank>
    friend constexpr StridedViewMut<U, OtherRank, OtherBrand>
    detail::frame_part_mut_(detail::FrameKey const& key, StridedView<U, OtherRank> const& view,
                            detail::strided_axis_t<OtherRank> axis, std::size_t begin, std::size_t end) noexcept;

    template <std::size_t Parts, class U, std::size_t OtherRank, class OtherBrand, class Rule>
    friend constexpr auto detail::split_view_mut_by_(StridedViewMut<U, OtherRank, OtherBrand>&& whole,
                                                     detail::strided_axis_t<OtherRank> axis, Rule const& rule) noexcept;

    // The unique view of view, with no check (the doors of the parts).  The
    // mint proves that no two indexes of view name one element and that the
    // run of view belongs to the frame of Brand.  erase_brand takes the parts
    // of a unique view, and split_at and split_by cut them, so each result
    // keeps that proof of the elements.
    constexpr explicit StridedViewMut(StridedView<T, Rank> view) noexcept : view_{view} {}

    // The unique views of the positions [0, offset) and [offset, size) of
    // the axis of view, for an offset at most the size of the axis: the body
    // of split_at.  The indexes of a part are indexes of view, so no two of
    // them name one element, and the two parts hold different indexes, so they
    // share no element (part_of_ of StridedView).  The return type is
    // deduced, so the Record is named only where this class is complete.
    // O(rank).
    [[nodiscard]] static constexpr auto split_parts_(StridedView<T, Rank> const& view, Axis axis,
                                                     std::size_t offset) noexcept {
        std::size_t const size = view.lanes_.sizes[StridedView<T, Rank>::axis_number_(axis)];
        return Record<StridedViewMut, StridedViewMut>{StridedViewMut{view.part_of_(axis, 0, offset)},
                                                      StridedViewMut{view.part_of_(axis, offset, size)}};
    }

    // The plain view, which this view gives up.
    [[nodiscard]] constexpr StridedView<T, Rank> take_view_() noexcept {
        StridedView<T, Rank> const view = view_;
        view_.give_up_();
        return view;
    }

public:
    using element_type = T;
    using brand_type = Brand;
    static constexpr std::size_t static_rank = Rank;

    StridedViewMut(StridedViewMut const&) = delete(
        "a StridedViewMut is the one writer of its elements: a copy would be "
        "a second writer");
    StridedViewMut& operator=(StridedViewMut const&) = delete("a StridedViewMut is the one writer of its elements: a "
                                                              "copy would be a second writer");
    constexpr StridedViewMut(StridedViewMut&& other) noexcept : view_{other.take_view_()} {}
    constexpr StridedViewMut& operator=(StridedViewMut&& other) noexcept {
        StridedView<T, Rank> const view = other.take_view_();
        view_ = view;
        return *this;
    }
    ~StridedViewMut() = default;

    [[nodiscard]] constexpr std::size_t rank() const noexcept { return view_.rank(); }
    [[nodiscard]] constexpr std::size_t count() const noexcept { return view_.count(); }
    [[nodiscard]] constexpr bool is_dense() const noexcept { return view_.is_dense(); }

    // The sizes and the strides, rank() elements each.  The View borrows
    // this view.
    [[nodiscard]] constexpr View<std::size_t const> sizes() const& noexcept { return view_.sizes(); }
    void sizes() const&& = delete("the sizes of a temporary view dangle at the end of the full expression");
    [[nodiscard]] constexpr View<std::size_t const> strides() const& noexcept { return view_.strides(); }
    void strides() const&& = delete("the strides of a temporary view dangle at the end of the full expression");

    [[nodiscard]] constexpr std::size_t size(Axis axis) const noexcept
        requires(Rank != dynamic_rank && Rank > 0)
    {
        return view_.size(axis);
    }
    [[nodiscard]] constexpr std::size_t stride(Axis axis) const noexcept
        requires(Rank != dynamic_rank && Rank > 0)
    {
        return view_.stride(axis);
    }

    // The plain view of the elements, for a read.  A plain view copies, so a
    // plain view that writes would be a second writer, and the elements of
    // this view are const.  It has no brand, so it proves no difference of
    // two runs.
    [[nodiscard]] constexpr StridedView<T const, Rank> view() const& noexcept { return view_; }

    // The view with the axes first and second in place of each other.  A new
    // order of the axes keeps each index on its own element.
    [[nodiscard]] constexpr StridedViewMut transpose(Axis first, Axis second) && noexcept
        requires(Rank != dynamic_rank && Rank > 0)
    {
        StridedView<T, Rank> const view = view_.transpose(first, second);
        view_.give_up_();
        return StridedViewMut{view};
    }
};

namespace detail {

template <class T, std::size_t Rank, class Brand>
constexpr StridedView<T, Rank> writable_view_of_(StridedViewMut<T, Rank, Brand>& view) noexcept {
    return view.view_;
}

}  // namespace detail

// The unique view of the elements of the ViewMut run with the sizes and the
// strides, with the element at the zero index at the position offset of run,
// or no value.  The mint consumes run, so the view is the one writer of the
// run.  It gives no value in each case where mint_strided_view gives none,
// and for a view that holds an element, when two indexes can name one element
// by the test of detail::has_no_overlap_.  The run can have a fixed extent,
// as the frame door of a FixedArray gives it.  O(rank^2).
template <class T, class Brand, std::size_t RunExtent, class S, std::size_t SizesExtent, class D,
          std::size_t StridesExtent>
    requires CanMintStridedView<S, SizesExtent, D, StridesExtent>
[[nodiscard]] constexpr Option<StridedViewMut<T, detail::minted_rank<SizesExtent, StridesExtent>, Brand>>
mint_strided_view_mut(ViewMut<T, Brand, RunExtent> run, View<S, SizesExtent> sizes, View<D, StridesExtent> strides,
                      std::size_t offset) noexcept {
    constexpr std::size_t rank = detail::minted_rank<SizesExtent, StridesExtent>;
    using Minted = Option<StridedViewMut<T, rank, Brand>>;
    // The arms of a match would give the brand of the frame through a return
    // type that no template argument of the match names, so the mint takes
    // the view through CRUCIBLE_TRY.
    CRUCIBLE_TRY(view, mint_strided_view(detail::take_run_(run), sizes, strides, offset));
    if (view.count() != 0 && !detail::has_no_overlap_(detail::strided_lanes_of_(view))) {
        return Minted{none};
    }
    return Minted::some(StridedViewMut<T, rank, Brand>{view});
}

// The door that drops the brand of a unique view.  It consumes view, and it
// gives the unique view of the same elements on the erased identity
// DefaultBrand (foundation/Brand.h).  The door drops the proof that two runs
// differ: two erased views of one element type and one rank have one type.
// The erased view stays the one writer of its elements, because the door
// consumes view and a unique view does not copy.  A fixed kernel ABI cannot
// name the brand of a frame, so such an ABI takes the erased writer.  Nothing
// gives an erased view a brand back.  The constraint refuses a view that is
// on DefaultBrand.  The body of detail::erased_view_mut_ names the brand of
// the result, so the erased brand has one spelling in this door.  O(1).
namespace detail {

template <class T, std::size_t Rank, class Brand>
constexpr auto erased_view_mut_(StridedViewMut<T, Rank, Brand>&& view) noexcept {
    return StridedViewMut<T, Rank, ::foundation::brand::DefaultBrand>{view.take_view_()};
}

}  // namespace detail

template <class T, std::size_t Rank, ::foundation::brand::IsFreshBrand Brand>
[[nodiscard]] constexpr auto erase_brand(StridedViewMut<T, Rank, Brand>&& view) noexcept {
    return detail::erased_view_mut_(std::move(view));
}

// The door consumes the one writer, so a named unique view that stays with
// its holder gives no writer to it.  A const unique view writes nothing, so it
// gives no writer to the door.
template <class T, std::size_t Rank, ::foundation::brand::IsFreshBrand Brand>
void erase_brand(StridedViewMut<T, Rank, Brand>& view) =
    delete("erase_brand consumes the one writer, and a named StridedViewMut stays with its holder: pass "
           "std::move(view)");
template <class T, std::size_t Rank, ::foundation::brand::IsFreshBrand Brand>
void erase_brand(StridedViewMut<T, Rank, Brand> const& view) =
    delete("a const StridedViewMut writes nothing, so it gives no writer to erase_brand");

// ── The split ───────────────────────────────────────────────────────────

// The unique views of the positions [0, offset) and [offset, size) of the
// axis of whole, by the split, or no value when the offset is past the size
// of the axis.  Each part keeps the other axes of whole, its strides and its
// brand.  The door consumes whole, as the split of a ViewMut does, so the two
// parts are the writers of its elements, and no two indexes of the parts name
// one element.  A part of no position names no element, so a split at 0 or
// at the size gives one empty part.  The axis has a static rank, so an axis
// past the rank does not compile.  O(rank).
namespace detail {

template <class T, std::size_t Rank, class Brand>
constexpr auto split_view_mut_(StridedViewMut<T, Rank, Brand>&& whole, strided_axis_t<Rank> axis,
                               std::size_t offset) noexcept {
    using Parts = Record<StridedViewMut<T, Rank, Brand>, StridedViewMut<T, Rank, Brand>>;
    StridedView<T, Rank> const view = whole.take_view_();
    if (offset > view.size(axis)) [[unlikely]] {
        return Option<Parts>{none};
    }
    return Option<Parts>::some(StridedViewMut<T, Rank, Brand>::split_parts_(view, axis, offset));
}

}  // namespace detail

template <class T, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires(Rank != dynamic_rank && Rank > 0)
[[nodiscard]] constexpr Option<Record<StridedViewMut<T, Rank, Brand>, StridedViewMut<T, Rank, Brand>>>
split_at(StridedViewMut<T, Rank, Brand>&& whole, detail::strided_axis_t<Rank> axis, std::size_t offset) noexcept {
    return detail::split_view_mut_(std::move(whole), axis, offset);
}

// The Parts parts of the positions of one axis of whole at the cuts of rule,
// as split_by of a View of foundation/core/Region.h cuts the elements of a
// run: part p holds the positions [cut(p), cut(p + 1)) of the axis, and each
// part keeps the other axes of whole and its strides.  The door clamps each
// cut, so the parts cover the positions with no gap and no overlap for each
// rule, and the split gives no Option and has no check.  A part of no position
// names no element.  The axis has a static rank, so an axis past the rank does
// not compile.  O(Parts * rank), and Parts - 1 calls of rule.
namespace detail {

template <class T, std::size_t Rank>
constexpr StridedView<T, Rank> strided_part_(StridedView<T, Rank> const& view, strided_axis_t<Rank> axis,
                                             std::size_t begin, std::size_t end) noexcept {
    return view.part_of_(axis, begin, end);
}

}  // namespace detail

template <std::size_t Parts, class T, std::size_t Rank, class Rule>
    requires(Rank != dynamic_rank && Rank > 0) && CutRule<Rule, Parts>
[[nodiscard]] constexpr SplitParts<StridedView<T, Rank>, Parts>
split_by(StridedView<T, Rank> const& whole, detail::strided_axis_t<Rank> axis, Rule const& rule) noexcept {
    detail::CutPositions<Parts> const cuts =
        detail::cut_positions_<Parts>(rule, whole.size(axis), std::make_index_sequence<Parts>{});
    return [whole, axis, cuts]<std::size_t... Positions>(std::index_sequence<Positions...> /*parts*/) noexcept {
        return SplitParts<StridedView<T, Rank>, Parts>{
            detail::strided_part_(whole, axis, cuts.at[Positions], cuts.at[Positions + 1])...};
    }(std::make_index_sequence<Parts>{});
}

// The Parts parts of the positions of one axis of whole at the cuts of rule,
// by the split, as split_by of a view gives them, each with the brand of
// whole.  The door consumes whole, as split_at does, so the parts are the
// writers of its elements, and no two indexes of the parts name one element.
// O(Parts * rank), and Parts - 1 calls of rule.
namespace detail {

template <std::size_t Parts, class T, std::size_t Rank, class Brand, class Rule>
constexpr auto split_view_mut_by_(StridedViewMut<T, Rank, Brand>&& whole, strided_axis_t<Rank> axis,
                                  Rule const& rule) noexcept {
    auto const [... parts] = split_by<Parts>(whole.take_view_(), axis, rule);
    return SplitParts<StridedViewMut<T, Rank, Brand>, Parts>{StridedViewMut<T, Rank, Brand>{parts}...};
}

}  // namespace detail

template <std::size_t Parts, class T, std::size_t Rank, ::foundation::brand::IsBrand Brand, class Rule>
    requires(Rank != dynamic_rank && Rank > 0) && CutRule<Rule, Parts>
[[nodiscard]] constexpr SplitParts<StridedViewMut<T, Rank, Brand>, Parts>
split_by(StridedViewMut<T, Rank, Brand>&& whole, detail::strided_axis_t<Rank> axis, Rule const& rule) noexcept {
    return detail::split_view_mut_by_<Parts>(std::move(whole), axis, rule);
}

// A named unique view stays with the caller, so the parts of its split would
// be second writers of its elements.  A const unique view writes nothing, so
// it gives no writer of a part.
template <class T, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires(Rank != dynamic_rank && Rank > 0)
void split_at(StridedViewMut<T, Rank, Brand>&, detail::strided_axis_t<Rank>,
              std::size_t) = delete("a split takes the StridedViewMut by move: pass std::move(view)");
template <class T, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires(Rank != dynamic_rank && Rank > 0)
void split_at(StridedViewMut<T, Rank, Brand> const&, detail::strided_axis_t<Rank>,
              std::size_t) = delete("a const StridedViewMut writes nothing, so it gives no writer of a part");
template <std::size_t Parts, class T, std::size_t Rank, ::foundation::brand::IsBrand Brand, class Rule>
    requires(Rank != dynamic_rank && Rank > 0)
void split_by(StridedViewMut<T, Rank, Brand>&, detail::strided_axis_t<Rank>,
              Rule const&) = delete("a split takes the StridedViewMut by move: pass std::move(view)");
template <std::size_t Parts, class T, std::size_t Rank, ::foundation::brand::IsBrand Brand, class Rule>
    requires(Rank != dynamic_rank && Rank > 0)
void split_by(StridedViewMut<T, Rank, Brand> const&, detail::strided_axis_t<Rank>,
              Rule const&) = delete("a const StridedViewMut writes nothing, so it gives no writer of a part");

// ── The reborrow ────────────────────────────────────────────────────────
//
// reborrow(std::move(unique), body) gives body a unique view of the elements
// of unique, with its layout and its brand, and gives unique back after the
// body: alone for a body that gives void, and after the result in a Record
// for each other body, as the reborrow of a ViewMut of
// foundation/core/Region.h does.  The parent moves into the frame of the
// door, so the caller holds no name for it while the body runs.  So the body
// holds the one writer of the elements, and it can give that writer to a door
// that consumes a unique view, such as split_at.  The result of the body
// leaves the frame under the rule of each frame door (FrameResult of
// foundation/core/Choice.h), so no part of the lent view leaves the body.

namespace detail {

template <class T, std::size_t Rank, class Brand>
constexpr StridedViewMut<T, Rank, Brand> lent_view_mut_(StridedViewMut<T, Rank, Brand>& held) noexcept {
    return StridedViewMut<T, Rank, Brand>{held.view_};
}

template <class T, std::size_t Rank, class Brand>
constexpr StridedView<T, Rank> take_view_for_frame_(FrameKey const& /*key*/,
                                                    StridedViewMut<T, Rank, Brand>&& whole) noexcept {
    return whole.take_view_();
}

template <class Brand, class T, std::size_t Rank>
constexpr StridedViewMut<T, Rank, Brand> frame_part_mut_(FrameKey const& /*key*/, StridedView<T, Rank> const& view,
                                                         strided_axis_t<Rank> axis, std::size_t begin,
                                                         std::size_t end) noexcept {
    return StridedViewMut<T, Rank, Brand>{strided_part_(view, axis, begin, end)};
}

}  // namespace detail

// A body of a reborrow that reaches no place of a type that names the brand of
// the parent and that it can write, through a capture by reference, a
// pointer or a borrow (ReachesNoWriterOf of foundation/core/TypeWalk.h with
// the brand as its second target), such as a unique view of the type of the
// parent or a part of its split.  The lent view has the brand of the parent.
// The store gate of the frame doors reads a slot of a scope brand as no
// borrow slot (foundation/core/CaptureStore.h), so a body that could write
// such a slot could keep the lent view in it, beside the parent that the door
// gives back.  A slot of each other brand is a borrow slot of that gate
// already, so the walk runs only for a scope brand.
template <class Body, class T, std::size_t Rank, class Brand>
concept KeepsNoLentStridedView = (!detail::is_scope_brand_(^^Brand))
                              || ReachesNoWriterOf<std::remove_cvref_t<Body>, StridedViewMut<T, Rank, Brand>, Brand>;

// The body of a reborrow of a unique strided view: it takes the unique view
// of the brand of the parent with no throw, its result leaves the frame, it
// passes the gates (FrameGates of foundation/core/DoorGates.h), and it keeps
// no lent view.
template <class Body, class T, std::size_t Rank, class Brand>
concept StridedFrameBody = LentElement<T> && FrameGates<Body> && KeepsNoLentStridedView<Body, T, Rank, Brand>
                        && ::foundation::linear::LentNothrowCall<Body&&, StridedViewMut<T, Rank, Brand>>
                        && FrameResult<detail::body_result_t<Body&&, StridedViewMut<T, Rank, Brand>>, Brand>;

// A body that passes the gates, keeps no lent view, and whose result does not
// leave the frame: the result twin of the reborrow binds to it.
template <class Body, class T, std::size_t Rank, class Brand>
concept RefusedStridedFrameBody = FrameGates<Body> && KeepsNoLentStridedView<Body, T, Rank, Brand>
                               && ::foundation::linear::LentNothrowCall<Body&&, StridedViewMut<T, Rank, Brand>>
                               && (!FrameResult<detail::body_result_t<Body&&, StridedViewMut<T, Rank, Brand>>, Brand>);

// A body that passes the gates and reaches a unique view of the type of the
// parent that it can write: the keep twin of the reborrow binds to it.
template <class Body, class T, std::size_t Rank, class Brand>
concept KeepingStridedFrameBody = FrameGates<Body> && (!KeepsNoLentStridedView<Body, T, Rank, Brand>)
                               && ::foundation::linear::LentCall<Body&&, StridedViewMut<T, Rank, Brand>>;

template <class T, std::size_t Rank, class Brand, class Body>
    requires StridedFrameBody<Body, T, Rank, Brand>
[[= ::foundation::linear::two_names_door{}]] [[nodiscard]] constexpr detail::frame_return_t<
    detail::body_result_t<Body&&, StridedViewMut<T, Rank, Brand>>, StridedViewMut<T, Rank, Brand>>
    reborrow(StridedViewMut<T, Rank, Brand>&& view, Body&& body) noexcept {
    // The frame holds the parent while the body runs, so no name of the caller
    // reaches the elements in that time.  The door gives the held parent and
    // the lent view of its elements to one call, so it states two_names_door.
    using Unique = StridedViewMut<T, Rank, Brand>;
    using Given = detail::body_result_t<Body&&, Unique>;
    Unique held{std::move(view)};
    if constexpr (std::is_void_v<Given>) {
        ::foundation::linear::call_lent(static_cast<Body&&>(body), detail::lent_view_mut_(held));
        return held;
    } else {
        return detail::frame_return_t<Given, Unique>{
            ::foundation::linear::call_lent(static_cast<Body&&>(body), detail::lent_view_mut_(held)), std::move(held)};
    }
}

template <class T, std::size_t Rank, class Brand, class Body>
    requires RefusedStridedFrameBody<Body, T, Rank, Brand>
void reborrow(StridedViewMut<T, Rank, Brand>&&, Body&&) = delete(
    "the result of a reborrow leaves the frame: give a value with no reference, no address and no brand of the frame");

template <class T, std::size_t Rank, class Brand, class Body>
    requires KeepingStridedFrameBody<Body, T, Rank, Brand>
void reborrow(StridedViewMut<T, Rank, Brand>&&, Body&&) =
    delete("a body of a reborrow reaches a StridedViewMut of the parent type that it can write, so it could keep the "
           "lent view beside the parent: give the body no such reference, and consume the lent view in the body");

template <class T, std::size_t Rank, class Brand, class Body>
    requires LinearBody<Body>
void reborrow(StridedViewMut<T, Rank, Brand>&&, Body&&) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

template <class T, std::size_t Rank, class Brand, class Body>
    requires StoringElementOf<Body, T> && ::foundation::linear::LentCall<Body&&, StridedViewMut<T, Rank, Brand>>
void reborrow(StridedViewMut<T, Rank, Brand>&&, Body&&) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A named unique view stays with the caller, so the unique view of the body
// would be a second writer of its elements.  A const unique view writes
// nothing.
template <class T, std::size_t Rank, class Brand, class Body>
void reborrow(StridedViewMut<T, Rank, Brand>&,
              Body&&) = delete("a reborrow takes the StridedViewMut by move: pass std::move(view)");
template <class T, std::size_t Rank, class Brand, class Body>
void reborrow(StridedViewMut<T, Rank, Brand> const&,
              Body&&) = delete("a const StridedViewMut writes nothing, so it gives no writer to a body");

// ── The walk ────────────────────────────────────────────────────────────

namespace detail {

// The axes of a walk after the walk drops each axis of size one and merges
// each pair of neighbor axes that each view reads as one axis: the sizes, and
// the strides of each view.
template <std::size_t Views, std::size_t Capacity>
struct WalkPlan {
    std::size_t rank = 0;
    std::size_t sizes[Capacity]{};
    std::size_t strides[Views][Capacity]{};
};

// The plan of a walk over views that hold an element and have the sizes of
// shape.  Two neighbor axes merge when the outer stride of each view is the
// inner stride times the inner size: the outer axis then steps over exactly
// the inner run, and the merged axis visits the same offsets in the same
// row-major order.  Each kept axis has a size above one and the count is at
// most max_strided_count, so no product wraps.  O(rank * views).
template <class Shape, class... Lanes>
[[nodiscard]] constexpr WalkPlan<sizeof...(Lanes), Shape::capacity> plan_walk_(Shape const& shape,
                                                                               Lanes const&... lanes) noexcept {
    constexpr std::size_t views = sizeof...(Lanes);
    WalkPlan<views, Shape::capacity> plan{};
    for (std::size_t axis = 0; axis < shape.rank(); ++axis) {
        std::size_t const size = shape.sizes[axis];
        if (size == 1) continue;
        std::size_t const strides[views] = {lanes.strides[axis]...};
        if (plan.rank > 0) {
            std::size_t const last = plan.rank - 1;
            bool is_mergeable = true;
            for (std::size_t view = 0; view < views; ++view) {
                is_mergeable = is_mergeable && plan.strides[view][last] == strides[view] * size;
            }
            if (is_mergeable) {
                plan.sizes[last] *= size;
                for (std::size_t view = 0; view < views; ++view) {
                    plan.strides[view][last] = strides[view];
                }
                continue;
            }
        }
        plan.sizes[plan.rank] = size;
        for (std::size_t view = 0; view < views; ++view) {
            plan.strides[view][plan.rank] = strides[view];
        }
        ++plan.rank;
    }
    return plan;
}

// The inner loop of a walk when each view reads consecutive elements.
template <class Body, class... Ts>
constexpr void walk_dense_row_(Body& body, std::size_t length, Ts*... rows) noexcept {
    for (std::size_t position = 0; position < length; ++position) {
        ::foundation::linear::call_lent(body, rows[position]...);
    }
}

// The inner loop of a walk when the first view reads consecutive elements and
// a different view steps over elements.  The first view of a kernel is
// usually its output, so the store goes to consecutive elements, and the
// optimizer can build each vector of a stepped view from its elements.  steps
// holds the step of each view, the first view too.
template <class Body, std::size_t... Is, class First, class... Rest>
constexpr void walk_first_dense_row_(Body& body, std::index_sequence<Is...> /*rest*/, std::size_t length,
                                     std::size_t const (&steps)[1 + sizeof...(Rest)], First* first,
                                     Rest*... rest) noexcept {
    for (std::size_t position = 0; position < length; ++position) {
        ::foundation::linear::call_lent(body, first[position], rest[position * steps[Is + 1]]...);
    }
}

// The inner loop of a walk when the first view steps over elements.
template <class Body, std::size_t... Is, class First, class... Rest>
constexpr void walk_strided_row_(Body& body, std::index_sequence<Is...> /*rest*/, std::size_t length,
                                 std::size_t const (&steps)[1 + sizeof...(Rest)], First* first,
                                 Rest*... rest) noexcept {
    for (std::size_t position = 0; position < length; ++position) {
        ::foundation::linear::call_lent(body, first[position * steps[0]], rest[position * steps[Is + 1]]...);
    }
}

// One step of the outer axes of a walk: the counters and the offsets of the
// next row.  The step changes the inner outer axis first, so the rows come in
// row-major order.  After the last row, the counters and the offsets come
// back to zero, and the walk reads no element at them.
template <std::size_t Views, std::size_t Capacity>
constexpr void step_rows_(WalkPlan<Views, Capacity> const& plan, std::size_t (&counters)[Capacity],
                          std::size_t (&offsets)[Views]) noexcept {
    for (std::size_t axis = plan.rank - 1; axis-- > 0;) {
        if (++counters[axis] < plan.sizes[axis]) {
            for (std::size_t view = 0; view < Views; ++view) {
                offsets[view] += plan.strides[view][axis];
            }
            return;
        }
        counters[axis] = 0;
        for (std::size_t view = 0; view < Views; ++view) {
            offsets[view] -= (plan.sizes[axis] - 1) * plan.strides[view][axis];
        }
    }
}

// The read of a view along a row of a walk whose first view reads
// consecutive elements: Unit for a stride of one, which reads with no product
// of the stride, so the optimizer loads the elements of the view as a vector,
// and Stepped for each other stride.
enum class WalkRead : std::uint8_t {
    Unit,
    Stepped,
};

// The reads of the views after the first, as template arguments.
template <WalkRead... Reads>
struct WalkReads final {};

// The element at position of the row of a view with the read Read.
template <WalkRead Read, class T>
[[nodiscard]] CRUCIBLE_INLINE constexpr T& read_walk_row_(T* row, std::size_t position, std::size_t step) noexcept {
    if constexpr (Read == WalkRead::Unit) {
        return row[position];
    } else {
        return row[position * step];
    }
}

// The inner loop of a walk when the first view reads consecutive elements,
// with the read of each other view as a template argument.  A Unit view gives
// the optimizer a vector load, as in the raw loop, and only a Stepped view
// builds its vector from single loads.
template <WalkRead... Reads, class Body, std::size_t... Is, class First, class... Rest>
constexpr void walk_read_row_(WalkReads<Reads...> /*reads*/, Body& body, std::index_sequence<Is...> /*rest*/,
                              std::size_t length, std::size_t const (&steps)[1 + sizeof...(Rest)], First* first,
                              Rest*... rest) noexcept {
    for (std::size_t position = 0; position < length; ++position) {
        ::foundation::linear::call_lent(body, first[position], read_walk_row_<Reads>(rest, position, steps[Is + 1])...);
    }
}

// Calls next with the reads of the views from the index Done on, as template
// arguments: Unit for a step of one, else Stepped.  The first view is not in
// the list, so a walk of k views has 2^(k-1) lists.
template <std::size_t Done, std::size_t Views, WalkRead... Chosen, class Next>
constexpr void choose_walk_reads_(std::size_t const (&steps)[Views], Next const& next) noexcept {
    if constexpr (Done == Views) {
        ::foundation::linear::call_lent(next, WalkReads<Chosen...>{});
    } else if (steps[Done] == 1) {
        choose_walk_reads_<Done + 1, Views, Chosen..., WalkRead::Unit>(steps, next);
    } else {
        choose_walk_reads_<Done + 1, Views, Chosen..., WalkRead::Stepped>(steps, next);
    }
}

// The loops of the rows of a walk.
enum class WalkRows : std::uint8_t {
    // Three loops: each view dense, the first view dense, and no view known
    // dense.  The stated order of the pointwise walk takes them: a body of
    // lanes there gets no vector loop from the reads.
    Fixed,
    // The three loops, and a loop for each list of reads of a row with a
    // dense first view, a view of a short step and no view of a long step:
    // 2^(k-1) - 1 more loops for k views.  walk() takes them.
    ByReads,
};

// The largest step of a short step, in bytes: the bytes of a cache line.  A
// row with a view of a short step and dense views reads the dense views as
// vectors, as the raw loop does.  A view of a longer step reads one line for
// each element.  There the loop that reads each view with its step of run
// time keeps more loads in flight, so the row keeps that loop.
inline constexpr std::size_t short_step_bytes = 64;

// The loops of a walk over the plan of count elements: each row of the inner
// axis, in row-major order.  The count of the rows is a number before the
// first row, so the outer loop is a counted loop around the inner loop, with
// one exit.  The tests of the inner strides do not change during the walk,
// so each kind of row has a loop of its own (WalkRows), and a row with a
// first view that is not dense has the loop of no view known dense.
// The index pack counts the views after the first one.
template <WalkRows Rows, class Body, std::size_t... Is, std::size_t Capacity, class First, class... Rest>
constexpr void run_walk_(Body& body, std::index_sequence<Is...> rest_views,
                         WalkPlan<1 + sizeof...(Rest), Capacity> const& plan, std::size_t count, First* first,
                         Rest*... rest) noexcept {
    if (plan.rank == 0) {
        ::foundation::linear::call_lent(body, *first, *rest...);
        return;
    }
    std::size_t const inner = plan.rank - 1;
    std::size_t const length = plan.sizes[inner];
    std::size_t const rows = count / length;
    std::size_t counters[Capacity]{};
    std::size_t offsets[1 + sizeof...(Rest)]{};
    bool const is_first_dense = plan.strides[0][inner] == 1;
    if (is_first_dense && ((plan.strides[Is + 1][inner] == 1) && ...)) {
        for (std::size_t row = 0; row < rows; ++row) {
            walk_dense_row_(body, length, first + offsets[0], (rest + offsets[Is + 1])...);
            step_rows_(plan, counters, offsets);
        }
        return;
    }
    std::size_t const steps[1 + sizeof...(Rest)] = {plan.strides[0][inner], plan.strides[Is + 1][inner]...};
    if constexpr (Rows == WalkRows::ByReads) {
        if (is_first_dense && ((steps[Is + 1] * sizeof(Rest) < short_step_bytes) && ...)) {
            choose_walk_reads_<1, 1 + sizeof...(Rest)>(
                steps, [&]<WalkRead... Reads>(WalkReads<Reads...> reads) noexcept {
                    if constexpr (((Reads == WalkRead::Unit) && ...)) {
                        // The loop of each view dense takes such a row.
                        ::foundation::core::unreachable();
                    } else {
                        for (std::size_t row = 0; row < rows; ++row) {
                            walk_read_row_(reads, body, rest_views, length, steps, first + offsets[0],
                                           (rest + offsets[Is + 1])...);
                            step_rows_(plan, counters, offsets);
                        }
                    }
                });
            return;
        }
    }
    if (is_first_dense) {
        for (std::size_t row = 0; row < rows; ++row) {
            walk_first_dense_row_(body, rest_views, length, steps, first + offsets[0], (rest + offsets[Is + 1])...);
            step_rows_(plan, counters, offsets);
        }
        return;
    }
    for (std::size_t row = 0; row < rows; ++row) {
        walk_strided_row_(body, rest_views, length, steps, first + offsets[0], (rest + offsets[Is + 1])...);
        step_rows_(plan, counters, offsets);
    }
}

}  // namespace detail

// The arguments of a walk: a body that takes the element of each view with
// no throw, and holds no linear value by value.  The walk calls the body, and
// a call is no consume.  The body stores no borrow of an element outside the
// walk and keeps none for its next call, so a walk of a unique view leaves no
// second writer of an element after the call (RepeatGates of
// foundation/core/DoorGates.h).  No element that
// the body writes can keep a borrow of a local of the body (LentElement).
template <class Body, class... Ts>
concept CanWalk = ((std::is_const_v<Ts> || LentElement<Ts>) && ...)
               && ::foundation::linear::LentNothrowCall<Body&, Ts&...> && RepeatGates<Body, Ts&...>;

// A body of a walk that holds a linear value by value: the deleted twin of
// each walk binds to it (LinearBody of foundation/core/DoorGates.h).
template <class Body, class... Ts>
concept LinearWalkBody = LinearBody<Body>;

// A body of a walk that stores a borrow outside the walk or keeps one for its next
// call, or that writes an element that can keep a borrow: the store twin of each
// walk binds to it.  The capture facts come before the call.
template <class Body, class... Ts>
concept StoringWalkBody = ::foundation::linear::HoldsNoLinearValue<Body>
                       && (!RepeatGates<Body, Ts&...> || !((std::is_const_v<Ts> || LentElement<Ts>) && ...))
                       && ::foundation::linear::LentCall<Body&, Ts&...>;

namespace detail {

// The walk over views whose sizes the caller proved equal: the plan, then
// the loops.  O(count) calls of body, and O(rank * views) for the plan.
template <class Body, class First, class... Rest, std::size_t Rank>
constexpr void walk_equal_views_(Body& body, StridedView<First, Rank> const& first,
                                 StridedView<Rest, Rank> const&... rest) noexcept {
    std::size_t const count = first.count();
    if (count == 0) return;
    auto const& shape = strided_lanes_of_(first);
    auto const plan = plan_walk_(shape, shape, strided_lanes_of_(rest)...);
    run_walk_<WalkRows::ByReads>(body, std::index_sequence_for<Rest...>{}, plan, count, strided_first_of_(first),
                                 strided_first_of_(rest)...);
}

}  // namespace detail

// Calls body one time for each index of the sizes of the views, in row-major
// order, with the element at that index of each view: the walk.  The views
// have one rank parameter.  The walk gives ShapeMismatch, and calls body for
// no index, when the sizes of a view differ from the sizes of first.
// O(count) calls of body, and O(rank * views) for the plan.
template <class Body, class First, class... Rest, std::size_t Rank>
    requires CanWalk<Body, First, Rest...>
[[nodiscard]] constexpr Result<Unit, ShapeMismatch> walk(Body&& body, StridedView<First, Rank> first,
                                                         StridedView<Rest, Rank>... rest) noexcept {
    auto const& shape = detail::strided_lanes_of_(first);
    if (!(detail::same_sizes_(shape, detail::strided_lanes_of_(rest)) && ...)) {
        return err(ShapeMismatch{});
    }
    detail::walk_equal_views_(static_cast<repeat_body_t<Body, First&, Rest&...>&>(body), first, rest...);
    return Unit{};
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearWalkBody).
template <class Body, class First, class... Rest, std::size_t Rank>
    requires LinearWalkBody<Body, First, Rest...>
void walk(Body&& body, StridedView<First, Rank> first,
          StridedView<Rest, Rank>... rest) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that stores a borrow of an element outside the walk binds to this
// overload, so the refusal gives its reason (StoringWalkBody).
template <class Body, class First, class... Rest, std::size_t Rank>
    requires StoringWalkBody<Body, First, Rest...>
void walk(Body&& body, StridedView<First, Rank> first,
          StridedView<Rest, Rank>... rest) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// The walk above with the elements of the unique view first as its first
// view.  The walk borrows first for the call, so the plain view of first that
// it walks is a part of the one writer.  It calls the walk above, so it gives
// the same result in the same order, and ShapeMismatch for views of other
// sizes.  O(count) calls of body, and O(rank * views) for the plan.
template <class Body, class First, class... Rest, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires CanWalk<Body, First, Rest...>
[[nodiscard]] constexpr Result<Unit, ShapeMismatch> walk(Body&& body, StridedViewMut<First, Rank, Brand>& first,
                                                         StridedView<Rest, Rank>... rest) noexcept {
    return walk(static_cast<Body&&>(body), detail::writable_view_of_(first), rest...);
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearWalkBody).
template <class Body, class First, class... Rest, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires LinearWalkBody<Body, First, Rest...>
void walk(Body&& body, StridedViewMut<First, Rank, Brand>& first,
          StridedView<Rest, Rank>... rest) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

template <class Body, class First, class... Rest, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires StoringWalkBody<Body, First, Rest...>
void walk(Body&& body, StridedViewMut<First, Rank, Brand>& first,
          StridedView<Rest, Rank>... rest) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A const unique view writes nothing, so it gives no writer to the walk.  A
// moved unique view is no borrow of the writer that the caller keeps.
template <class Body, class First, class... Rest, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires CanWalk<Body, First, Rest...>
void walk(Body&& body, StridedViewMut<First, Rank, Brand> const& first, StridedView<Rest, Rank>... rest) =
    delete("a const StridedViewMut writes nothing, so it gives no writer to the walk: walk its view() to read");
template <class Body, class First, class... Rest, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires CanWalk<Body, First, Rest...>
void walk(Body&& body, StridedViewMut<First, Rank, Brand>&& first, StridedView<Rest, Rank>... rest) =
    delete("the walk borrows a named StridedViewMut for the call: pass the view, not std::move(view)");

// ── The scope ───────────────────────────────────────────────────────────

// The coordinates of an index below the sizes of the BrandedStridedView of
// Brand.  Only that view makes one: index() checks it, and indices() gives
// each one in row-major order.
template <std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires StridedRank<Rank>
class StridedIndex final {
    detail::StridedCoordinates<Rank> coordinates_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <class T, std::size_t OtherRank, ::foundation::brand::IsBrand OtherBrand>
        requires ViewElement<T> && StridedRank<OtherRank>
    friend class BrandedStridedView;
    friend class detail::StridedIndexCursor<Rank, Brand>;

    constexpr explicit StridedIndex(detail::StridedCoordinates<Rank> const& coordinates) noexcept
        : coordinates_{coordinates} {}

public:
    // The coordinates, one for each axis: the first rank() values of the C
    // array.  The View borrows this index.  The rank is at most the capacity,
    // so the optimizer removes the test of the window.
    [[nodiscard]] constexpr View<std::size_t const> coordinates() const& noexcept {
        return detail::view_of_array_(coordinates_.values)
            .window(0, coordinates_.rank())
            .expect("the rank fits the coordinates");
    }
    void
    coordinates() const&& = delete("the coordinates of a temporary index dangle at the end of the full expression");

    [[nodiscard]] friend constexpr bool operator==(StridedIndex const& left, StridedIndex const& right) noexcept {
        if (left.coordinates_.rank() != right.coordinates_.rank()) return false;
        for (std::size_t axis = 0; axis < left.coordinates_.rank(); ++axis) {
            if (left.coordinates_.values[axis] != right.coordinates_.values[axis]) return false;
        }
        return true;
    }
};

namespace detail {

// The position of a loop over the indexes of a branded strided view: the
// next index, the sizes, and the count of the indexes that remain.  A read or
// a step with no index left ends the process in each build.  The loop
// compares the cursor with the end first, so the optimizer removes the two
// checks.  The step changes the last axis first: the row-major order of the
// walk.
template <std::size_t Rank, ::foundation::brand::IsBrand Brand>
class StridedIndexCursor {
    StridedCoordinates<Rank> at_{};
    StridedCoordinates<Rank> sizes_{};
    std::size_t remaining_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    friend class StridedIndexRange<Rank, Brand>;

    constexpr StridedIndexCursor(StridedCoordinates<Rank> const& sizes, std::size_t remaining) noexcept
        : at_{StridedCoordinates<Rank>::of_rank(sizes.rank())}, sizes_{sizes}, remaining_{remaining} {}

public:
    [[nodiscard]] CRUCIBLE_INLINE constexpr StridedIndex<Rank, Brand> operator*() const noexcept {
        if (remaining_ == 0) [[unlikely]] {
            fatal("a read through the end cursor of a loop over the indexes of a strided view");
        }
        return StridedIndex<Rank, Brand>{at_};
    }

    CRUCIBLE_INLINE constexpr StridedIndexCursor& operator++() noexcept {
        if (remaining_ == 0) [[unlikely]] {
            fatal("a step past the end cursor of a loop over the indexes of a strided view");
        }
        --remaining_;
        if (remaining_ == 0) return *this;
        // An index remains, so a carry stops at an axis before the first.
        for (std::size_t axis = sizes_.rank(); axis-- > 0;) {
            if (++at_.values[axis] < sizes_.values[axis]) break;
            at_.values[axis] = 0;
        }
        return *this;
    }

    [[nodiscard]] friend constexpr bool operator==(StridedIndexCursor const& cursor, StridedIndexEnd) noexcept {
        return cursor.remaining_ == 0;
    }
};

// Each index of a branded strided view, in row-major order.
template <std::size_t Rank, ::foundation::brand::IsBrand Brand>
class StridedIndexRange {
    StridedCoordinates<Rank> sizes_{};
    std::size_t count_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <class T, std::size_t OtherRank, ::foundation::brand::IsBrand OtherBrand>
        requires ViewElement<T> && StridedRank<OtherRank>
    friend class ::foundation::core::BrandedStridedView;

    constexpr StridedIndexRange(StridedCoordinates<Rank> const& sizes, std::size_t count) noexcept
        : sizes_{sizes}, count_{count} {}

public:
    [[nodiscard]] constexpr StridedIndexCursor<Rank, Brand> begin() const noexcept {
        return StridedIndexCursor<Rank, Brand>{sizes_, count_};
    }
    [[nodiscard]] static constexpr StridedIndexEnd end() noexcept { return StridedIndexEnd{}; }
};

}  // namespace detail

// The public name of the range that indices() of a branded strided view
// gives.  A caller can name its type and call its begin() and end().  The
// constructor stays private.
template <std::size_t Rank, ::foundation::brand::IsBrand Brand>
using StridedIndexRange = detail::StridedIndexRange<Rank, Brand>;

// The arguments of mint_strided_scope: a body that takes the branded view of
// the scope with no throw, holds no linear value by value, stores no borrow
// outside the scope (FrameGates of foundation/core/DoorGates.h), writes no
// element that can keep a borrow (LentElement), and gives a
// value that does not hold the brand (LeavesScope of
// foundation/core/ScopeMint.h).  The mint calls the body, and a call is no
// consume.
template <class T, std::size_t Rank, class Body, class Brand>
concept CanMintStridedScope =
    ::foundation::brand::IsBrand<Brand> && (std::is_const_v<T> || LentElement<T>)
    && ::foundation::linear::LentNothrowCall<Body&&, BrandedStridedView<T, Rank, Brand>> && FrameGates<Body>
    && !std::is_void_v<::foundation::linear::lent_result_t<Body&&, BrandedStridedView<T, Rank, Brand>>>
    && LeavesScope<::foundation::linear::lent_result_t<Body&&, BrandedStridedView<T, Rank, Brand>>, Brand>;

// The arguments of the scope of a unique view: the arguments of
// mint_strided_scope, and a result of the body that borrows only from calls
// (BorrowsOnlyFromCalls of foundation/core/Choice.h).  The branded view of the scope
// writes, so a reference in the result would be a writer that outlives the
// borrow of the call, and a plain view would read the elements after it.
template <class T, std::size_t Rank, class Body, class Brand>
concept CanMintUniqueStridedScope =
    CanMintStridedScope<T, Rank, Body, Brand>
    && BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<Body&&, BrandedStridedView<T, Rank, Brand>>>;

namespace detail {

// The result of mint_strided_scope: the result of the body, as a value.
template <class Body, class T, std::size_t Rank, class Brand>
using strided_scope_result_t =
    std::decay_t<::foundation::linear::lent_result_t<Body&&, BrandedStridedView<T, Rank, Brand>>>;

}  // namespace detail

// The two mints of a strided scope.  BrandedStridedView names them as
// friends, and this header defines them after BrandedStridedView.
template <class... Refused, class T, std::size_t Rank, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0 && CanMintStridedScope<T, Rank, Body, Fresh>)
[[nodiscard]] constexpr scope_result_t<Fresh, detail::strided_scope_result_t<Body, T, Rank, Fresh>>
mint_strided_scope(StridedView<T, Rank> view, Body&& body) noexcept;
template <class... Refused, class T, std::size_t Rank, ::foundation::brand::IsBrand Brand, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0 && CanMintUniqueStridedScope<T, Rank, Body, Fresh>)
[[nodiscard]] constexpr scope_result_t<Fresh, detail::strided_scope_result_t<Body, T, Rank, Fresh>>
mint_strided_scope(StridedViewMut<T, Rank, Brand>& view, Body&& body) noexcept;

// The strided view of one scope.  It comes only from mint_strided_scope and
// from parallel(), and its sizes never change, so each StridedIndex<Rank,
// Brand> stays below them.  It holds the strided view that the mint took.
// The friends that build one are the two mints, with the fresh brand of their
// instance, and parallel() of a branded strided view of the same brand, from
// a strided view of the same sizes.
template <class T, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires ViewElement<T> && StridedRank<Rank>
class[[= ::foundation::transfer::refers{^^T}]] BrandedStridedView final {
    StridedView<T, Rank> view_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <class... Refused, class U, std::size_t OtherRank, class Body, ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0 && CanMintStridedScope<U, OtherRank, Body, Fresh>)
    friend constexpr scope_result_t<Fresh, detail::strided_scope_result_t<Body, U, OtherRank, Fresh>>
    mint_strided_scope(StridedView<U, OtherRank> view, Body&& body) noexcept;
    template <class... Refused, class U, std::size_t OtherRank, ::foundation::brand::IsBrand ViewBrand, class Body,
              ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0 && CanMintUniqueStridedScope<U, OtherRank, Body, Fresh>)
    friend constexpr scope_result_t<Fresh, detail::strided_scope_result_t<Body, U, OtherRank, Fresh>>
    mint_strided_scope(StridedViewMut<U, OtherRank, ViewBrand>& view, Body&& body) noexcept;
    template <class U, std::size_t OtherRank, ::foundation::brand::IsBrand OtherBrand>
        requires ViewElement<U> && StridedRank<OtherRank>
    friend class BrandedStridedView;
    template <class U, std::size_t OtherRank, class OtherBrand>
    friend constexpr StridedView<U, OtherRank>
    detail::writable_view_of_(BrandedStridedView<U, OtherRank, OtherBrand> const& view) noexcept;

    constexpr explicit BrandedStridedView(StridedView<T, Rank> view) noexcept : view_{view} {}

    // The coordinates as an index, or no value when a coordinate is at or
    // past its size.
    [[nodiscard]] constexpr Option<StridedIndex<Rank, Brand>>
    checked_index_(detail::StridedCoordinates<Rank> const& coordinates) const noexcept {
        auto const& lanes = detail::strided_lanes_of_(view_);
        for (std::size_t axis = 0; axis < lanes.rank(); ++axis) {
            if (coordinates.values[axis] >= lanes.sizes[axis]) return Option<StridedIndex<Rank, Brand>>{none};
        }
        return Option<StridedIndex<Rank, Brand>>::some(StridedIndex<Rank, Brand>{coordinates});
    }

public:
    // The plain view of the elements, for a read.  A plain view copies, so a
    // plain view that writes would be a second writer after the scope, and
    // the elements of this view are const.  It has no brand, so an index of
    // the scope proves nothing about it.
    [[nodiscard]] constexpr StridedView<T const, Rank> view() const noexcept { return view_; }

    [[nodiscard]] constexpr std::size_t rank() const noexcept { return view_.rank(); }
    [[nodiscard]] constexpr View<std::size_t const> sizes() const& noexcept { return view_.sizes(); }
    void sizes() const&& = delete("the sizes of a temporary view dangle at the end of the full expression");

    // The index of the coordinates, one for each axis of a static rank, or no
    // value when a coordinate is at or past its size: one compare for each
    // axis.  A count of coordinates other than the rank does not compile.
    template <class... Coordinates>
        requires(Rank != dynamic_rank && sizeof...(Coordinates) == Rank
                 && (std::same_as<Coordinates, std::size_t> && ...))
    [[nodiscard]] constexpr Option<StridedIndex<Rank, Brand>> index(Coordinates... coordinates) const noexcept {
        detail::StridedCoordinates<Rank> values{};
        std::size_t axis = 0;
        ((values.values[axis++] = coordinates), ...);
        return checked_index_(values);
    }

    // The index of the coordinates in a View, or no value when its count is
    // not the rank or when a coordinate is at or past its size.
    template <class S, std::size_t Extent>
        requires std::same_as<std::remove_const_t<S>, std::size_t>
              && (Extent == dynamic_extent || Rank == dynamic_rank || Extent == Rank)
    [[nodiscard]] constexpr Option<StridedIndex<Rank, Brand>> index(View<S, Extent> coordinates) const noexcept {
        if (coordinates.size() != rank()) return Option<StridedIndex<Rank, Brand>>{none};
        auto values = detail::StridedCoordinates<Rank>::of_rank(rank());
        std::size_t axis = 0;
        for (std::size_t const coordinate : coordinates) {
            values.values[axis] = coordinate;
            ++axis;
        }
        return checked_index_(values);
    }

    // Each index of this view, in the row-major order of the walk: the loop
    // `for (auto index : view.indices())`.  A view with no element gives no
    // index, and a view of rank zero gives one.
    [[nodiscard]] constexpr StridedIndexRange<Rank, Brand> indices() const noexcept {
        auto const& lanes = detail::strided_lanes_of_(view_);
        auto sizes = detail::StridedCoordinates<Rank>::of_rank(lanes.rank());
        for (std::size_t axis = 0; axis < lanes.rank(); ++axis) {
            sizes.values[axis] = lanes.sizes[axis];
        }
        return StridedIndexRange<Rank, Brand>{sizes, view_.count()};
    }

    // The element at an index of this view.  The brand proves each
    // coordinate below its size, so the invariant of the view proves the
    // element inside its run, and the read has no check.  The cost is rank()
    // products and sums.
    [[nodiscard]] constexpr T& at(StridedIndex<Rank, Brand> const& index) const noexcept {
        auto const& lanes = detail::strided_lanes_of_(view_);
        std::size_t offset = 0;
        for (std::size_t axis = 0; axis < lanes.rank(); ++axis) {
            offset += index.coordinates_.values[axis] * lanes.strides[axis];
        }
        return detail::strided_first_of_(view_)[offset];
    }

    // The branded view of other with the brand of this scope, or no value
    // when other has a different rank or different sizes: one compare for
    // each axis.  The sizes are equal and never change, so each index of the
    // scope is below the sizes of the result too, and at() of the result has
    // no check.  The inputs and the output of an elementwise kernel then
    // share one index.
    template <class U>
    [[nodiscard]] constexpr auto parallel(StridedView<U, Rank> other) const noexcept {
        using Parallel = Option<BrandedStridedView<U, Rank, Brand>>;
        if (!detail::same_sizes_(detail::strided_lanes_of_(view_), detail::strided_lanes_of_(other))) {
            return Parallel{none};
        }
        return Parallel::some(BrandedStridedView<U, Rank, Brand>{other});
    }
};

namespace detail {

template <class T, std::size_t Rank, class Brand>
constexpr StridedView<T, Rank> writable_view_of_(BrandedStridedView<T, Rank, Brand> const& view) noexcept {
    return view.view_;
}

}  // namespace detail

// Calls body with the branded view of view, with the fresh brand of the
// instance of the mint, and gives the result of body.  The pack refuses each
// explicit argument, so no caller names the brand.
template <class... Refused, class T, std::size_t Rank, class Body, ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0 && CanMintStridedScope<T, Rank, Body, Fresh>)
constexpr scope_result_t<Fresh, detail::strided_scope_result_t<Body, T, Rank, Fresh>>
mint_strided_scope(StridedView<T, Rank> view, Body&& body) noexcept {
    return ::foundation::linear::call_lent(static_cast<Body&&>(body), BrandedStridedView<T, Rank, Fresh>{view});
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <class... Refused, class T, std::size_t Rank, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires NamesNoArgument<Refused...> && LinearBody<Body>
void mint_strided_scope(StridedView<T, Rank> view, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that can store a borrow outside the scope binds to this overload, so
// the refusal gives its reason (StoringBody of foundation/core/DoorGates.h).
// The capture facts come before the call, so the twin makes no instance of an
// admitted generic body with its own brand.
template <class... Refused, class T, std::size_t Rank, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires NamesNoArgument<Refused...> && StoringBody<Body>
              && ::foundation::linear::LentCall<Body&&, BrandedStridedView<T, Rank, Fresh>>
void mint_strided_scope(StridedView<T, Rank> view, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// Calls body with the branded view of the elements of the unique view view,
// with the fresh brand of the instance of the mint, and gives the result of
// body: the scope above.  The mint borrows view for the call, so the branded
// view is a part of the one writer while body runs.  The mint refuses a body
// whose result can borrow the elements, so the result holds no writer.  The mint builds
// the branded view itself, so its own fresh brand is the brand of the scope.
// The pack refuses each explicit argument, so no caller names the brand.
// O(1), and one call of body.
template <class... Refused, class T, std::size_t Rank, ::foundation::brand::IsBrand Brand, class Body,
          ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0 && CanMintUniqueStridedScope<T, Rank, Body, Fresh>)
constexpr scope_result_t<Fresh, detail::strided_scope_result_t<Body, T, Rank, Fresh>>
mint_strided_scope(StridedViewMut<T, Rank, Brand>& view, Body&& body) noexcept {
    return ::foundation::linear::call_lent(static_cast<Body&&>(body),
                                           BrandedStridedView<T, Rank, Fresh>{detail::writable_view_of_(view)});
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <class... Refused, class T, std::size_t Rank, ::foundation::brand::IsBrand Brand, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires NamesNoArgument<Refused...> && LinearBody<Body>
void mint_strided_scope(StridedViewMut<T, Rank, Brand>& view, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that can store a borrow outside the scope binds to this overload, so
// the refusal gives its reason (StoringBody of foundation/core/DoorGates.h).
template <class... Refused, class T, std::size_t Rank, ::foundation::brand::IsBrand Brand, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires NamesNoArgument<Refused...> && StoringBody<Body>
              && ::foundation::linear::LentCall<Body&&, BrandedStridedView<T, Rank, Fresh>>
void mint_strided_scope(StridedViewMut<T, Rank, Brand>& view, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A const unique view writes nothing, so it gives no writer to a scope.  A
// moved unique view is no borrow of the writer that the caller keeps.
template <class... Refused, class T, std::size_t Rank, ::foundation::brand::IsBrand Brand, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0 && CanMintUniqueStridedScope<T, Rank, Body, Fresh>)
void mint_strided_scope(StridedViewMut<T, Rank, Brand> const& view, Body&& body) =
    delete("a const StridedViewMut writes nothing, so it gives no writer to a scope: give its view() to read");
template <class... Refused, class T, std::size_t Rank, ::foundation::brand::IsBrand Brand, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0 && CanMintUniqueStridedScope<T, Rank, Body, Fresh>)
void mint_strided_scope(StridedViewMut<T, Rank, Brand>&& view, Body&& body) =
    delete("the scope borrows a named StridedViewMut for the call: pass the view, not std::move(view)");

// Calls body one time for each index of the branded views of one scope, in
// row-major order, with the element at that index of each view: the walk,
// with its plan and its loops.  Each branded view of a brand has the sizes of
// the view of the scope, because parallel() compared them, so the walk has no
// compare and gives no error.  The walk reads the plain view of each branded
// view for the call, so body writes the elements of a branded view that
// writes.  O(count) calls of body, and O(rank * views) for the plan.
template <class Body, class First, class... Rest, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires CanWalk<Body, First, Rest...>
constexpr void walk(Body&& body, BrandedStridedView<First, Rank, Brand> const& first,
                    BrandedStridedView<Rest, Rank, Brand> const&... rest) noexcept {
    detail::walk_equal_views_(static_cast<repeat_body_t<Body, First&, Rest&...>&>(body),
                              detail::writable_view_of_(first), detail::writable_view_of_(rest)...);
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearWalkBody).
template <class Body, class First, class... Rest, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires LinearWalkBody<Body, First, Rest...>
void walk(Body&& body, BrandedStridedView<First, Rank, Brand> const& first,
          BrandedStridedView<Rest, Rank, Brand> const&... rest) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

template <class Body, class First, class... Rest, std::size_t Rank, ::foundation::brand::IsBrand Brand>
    requires StoringWalkBody<Body, First, Rest...>
void walk(Body&& body, BrandedStridedView<First, Rank, Brand> const& first,
          BrandedStridedView<Rest, Rank, Brand> const&... rest) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

}  // namespace foundation::core
