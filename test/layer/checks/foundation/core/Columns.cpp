// The compile-time checks of foundation/core/Columns.h.

#include <foundation/core/Columns.h>

#include <foundation/core/AllocTag.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

namespace detail::columns_checks {

// A brand that the checks name.  A program gets each brand from with_rows.
struct CheckBrand final {};

using Heap = HeapColumns<std::uint64_t, std::uint32_t>;
using Fixed = FixedColumns<8, std::uint64_t, std::uint32_t>;
using Columns = ColumnsView<std::uint64_t, std::uint32_t>;
using Rows = ColumnRows<CheckBrand, std::uint64_t, std::uint32_t>;

// The heap columns hold one HeapArray for each column and no second count.
static_assert(sizeof(Heap) == 2 * sizeof(HeapArray<std::uint64_t>));
static_assert(std::is_nothrow_move_constructible_v<Heap> && std::is_nothrow_move_assignable_v<Heap>);
static_assert(!std::is_copy_constructible_v<Heap> && !std::is_copy_assignable_v<Heap>);
static_assert(std::is_same_v<Heap::row_type, Record<std::uint64_t, std::uint32_t>>);

// The fixed columns hold their elements and one word of the count.  The key
// of the frames takes no byte, and it does not copy or move, so the columns do
// neither.
static_assert(sizeof(Fixed)
              == sizeof(Record<FixedArray<std::uint64_t, 8>, FixedArray<std::uint32_t, 8>, std::uint32_t>));
static_assert(!std::is_copy_constructible_v<Fixed> && !std::is_move_constructible_v<Fixed>);
static_assert(!std::is_copy_assignable_v<Fixed> && !std::is_move_assignable_v<Fixed>);
static_assert(Fixed::capacity == 8);

// A ColumnsView holds one View of each column, and only an owner builds one,
// so no caller joins two Views of two counts.  The rows of a scope hold one
// BrandedView of each column, and only with_rows builds them.
static_assert(sizeof(Columns) == 2 * sizeof(View<std::uint64_t const>));
static_assert(std::is_nothrow_copy_constructible_v<Columns> && std::is_nothrow_copy_assignable_v<Columns>);
static_assert(!std::is_constructible_v<Columns, Record<View<std::uint64_t const>, View<std::uint32_t const>>>);
static_assert(sizeof(Rows) == 2 * sizeof(BrandedView<std::uint64_t const, CheckBrand>));
static_assert(!std::is_constructible_v<Rows, Columns>);

// The two owners give one view type.  A View of temporary columns would
// dangle, so the twins refuse it.
static_assert(std::is_same_v<decltype(std::declval<Heap const&>().view()), Columns>);
static_assert(std::is_same_v<decltype(std::declval<Fixed const&>().view()), Columns>);
template <class Owner>
concept GivesView = requires(Owner&& owner) { static_cast<Owner&&>(owner).view(); };
static_assert(GivesView<Heap const&> && !GivesView<Heap const>);
static_assert(GivesView<Fixed const&> && !GivesView<Fixed const>);

// The reads of the rows: a row is a BrandedIndex of the scope, and a read
// gives a const element.
static_assert(std::is_same_v<decltype(std::declval<Rows const&>().try_row(0)), Option<BrandedIndex<CheckBrand>>>);
static_assert(
    std::is_same_v<decltype(std::declval<Rows const&>().at(index<1>(), std::declval<BrandedIndex<CheckBrand>>())),
                   std::uint32_t const&>);
static_assert(std::is_same_v<decltype(std::declval<Rows const&>().column(index<0>())),
                             BrandedView<std::uint64_t const, CheckBrand>>);

// The body of with_rows gives a value that does not hold the brand.
struct GivesCount final {
    template <class Brand>
    constexpr std::size_t operator()(ColumnRows<Brand, std::uint64_t, std::uint32_t> rows) const noexcept {
        return rows.size();
    }
};
struct GivesRow final {
    template <class Brand>
    constexpr Option<BrandedIndex<Brand>>
    operator()(ColumnRows<Brand, std::uint64_t, std::uint32_t> rows) const noexcept {
        return rows.try_row(0);
    }
};
struct GivesNothing final {
    template <class Brand>
    constexpr void operator()(ColumnRows<Brand, std::uint64_t, std::uint32_t>) const noexcept {}
};

// The gate of with_rows for the columns of the checks: a body of ReadsRows,
// with no writer of the columns in the body or in an argument.
template <class Body, class... Args>
concept ReadsCheckRows =
    ReadsRows<Body, CheckBrand, Rows, Args...> && ReachesNoColumnsWriter<Body, std::uint64_t, std::uint32_t>
    && (GivesNoColumnsWriter<Args, std::uint64_t, std::uint32_t> && ...);

static_assert(ReadsCheckRows<GivesCount>);
static_assert(!ReadsCheckRows<GivesRow>);
static_assert(!ReadsCheckRows<GivesNothing>);

// A body that holds the columns by a reference that writes could give them
// new storage while the rows of the scope name the old storage, also through
// a class that holds them.  The writer gate refuses it, and it admits a body
// that reads the columns.
template <class Held>
struct HoldsColumns final {
    Held& columns;
    template <class Brand>
    constexpr std::size_t operator()(ColumnRows<Brand, std::uint64_t, std::uint32_t> rows) const noexcept {
        return rows.size() + sizeof(columns);
    }
};
struct HolderOfColumns final {
    Heap columns;
};
static_assert(ReadsRows<HoldsColumns<Heap>, CheckBrand, Rows>);
static_assert(!ReadsCheckRows<HoldsColumns<Heap>>);
static_assert(!ReadsCheckRows<HoldsColumns<HolderOfColumns>>);
static_assert(ReadsCheckRows<HoldsColumns<Heap const>>);
static_assert(ReadsCheckRows<HoldsColumns<HolderOfColumns const>>);

// A body takes the state that it writes as an argument.  An argument that
// writes the columns, or a class that holds them, is refused as a capture is,
// and a const one and a writer of other state pass.
struct TakesArgument final {
    template <class Brand, class Arg>
    constexpr std::size_t operator()(ColumnRows<Brand, std::uint64_t, std::uint32_t> rows,
                                     Arg&& /*arg*/) const noexcept {
        return rows.size();
    }
};
static_assert(ReadsCheckRows<TakesArgument, std::size_t&>);
static_assert(ReadsCheckRows<TakesArgument, std::size_t>);
static_assert(ReadsCheckRows<TakesArgument, Heap const&>);
static_assert(ReadsCheckRows<TakesArgument, HolderOfColumns const&>);
static_assert(ReadsCheckRows<TakesArgument, Fixed&>);
static_assert(ReadsRows<TakesArgument, CheckBrand, Rows, Heap&>);
static_assert(!ReadsCheckRows<TakesArgument, Heap&>);
static_assert(!ReadsCheckRows<TakesArgument, HolderOfColumns&>);
static_assert(!ReadsCheckRows<TakesArgument, Heap>);

// The fill of the mint gives the Record of a row with no throw.  The parts
// of the Record are the columns.
struct FillsRow final {
    constexpr Record<std::uint64_t, std::uint32_t> operator()(std::size_t position) const noexcept {
        return {position, static_cast<std::uint32_t>(position)};
    }
};
struct FillsValue final {
    constexpr std::uint64_t operator()(std::size_t position) const noexcept { return position; }
};
struct FillsWithThrow final {
    Record<std::uint64_t> operator()(std::size_t position) const { return {position}; }
};
static_assert(CanMintHeapColumns<Alloc, FillsRow>);
static_assert(std::is_same_v<heap_columns_t<FillsRow>, Heap>);
static_assert(!CanMintHeapColumns<Alloc, FillsValue>);
static_assert(!CanMintHeapColumns<Alloc, FillsWithThrow>);
static_assert(!CanMintHeapColumns<int, FillsRow>);

// The columns of a FixedColumns in a constant evaluation: append, the Full of
// a full set, and the rows of a scope.
[[nodiscard]] consteval std::uint64_t fixed_rows_sum() noexcept {
    FixedColumns<3, std::uint64_t, std::uint32_t> columns{};
    std::uint64_t total = 0;
    for (std::uint32_t turn = 1; turn <= 4; ++turn) {
        columns.append({std::uint64_t{turn} * 10, turn})
            .match([&total](Index<3> at) noexcept { total += at.raw(); },
                   [&total](Full<Record<std::uint64_t, std::uint32_t>>) noexcept { total += 1000; });
    }
    return total + with_rows(columns.view(), [](auto rows) noexcept {
               std::uint64_t sum = 0;
               for (auto const row : rows.rows()) {
                   sum += rows.at(index<0>(), row) + rows.at(index<1>(), row);
               }
               return rows.try_row(3).is_none() ? sum : std::uint64_t{0};
           });
}
static_assert(fixed_rows_sum() == (0 + 1 + 2) + 1000 + (10 + 20 + 30) + (1 + 2 + 3));

}  // namespace detail::columns_checks

}  // namespace foundation::core
