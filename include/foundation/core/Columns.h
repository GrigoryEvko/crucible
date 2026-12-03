#pragma once

// The columns of the Region family: some parallel arrays of one count, one
// array for each part of a row.
//
//   HeapColumns<Ts...>  one HeapArray for each column, each of the count that
//                       the mint fixes
//   FixedColumns<N, Ts...>
//                       one FixedArray<T, N> for each column, in the object
//                       itself, and the count of the filled rows, at most N
//   ColumnsView<Ts...>  one View of the const elements of each column, all of
//                       one count.  Only an owner of columns gives one
//
// The parallel arrays of one count are one owner, so no code compares two
// counts.  A row of a scope reads each column with no check, and a row from
// outside takes one compare.
//
// Mint
//   mint_heap_columns(alloc, count, fill)
//                       count rows, the row at each position from one call of
//                       fill(position), which gives a Record<Ts...>.  Each
//                       part starts in its place in its column, so each
//                       element takes one write.  The types of the columns
//                       are the parts of the Record.  A count of zero
//                       allocates nothing.  An inlined fill keeps each part
//                       in registers.  A part that fill builds from smaller
//                       words, such as a View from its address and its
//                       count, can go through memory and come back with a
//                       wider load, whose store forward fails: such a fill
//                       gives a constant row, and the caller writes each row
//                       after the mint with set_row, as parts
//
// Rows
//   with_rows(view, body, args...)
//                       body gets the rows of the ColumnsView, with the fresh
//                       brand of the instance of the door, and then each
//                       argument with its value category, and the door gives
//                       the result of body.  The result must not hold the
//                       brand, as for mint_branded_scope of
//                       foundation/core/Branded.h.  A body that writes state
//                       of its caller takes it as an argument, because the
//                       store gate reads the captures of the body
//   A body or an argument that reaches a writer of a HeapColumns of the types
//   of the columns does not compile: a new storage of the columns would free
//   the storage that the rows name.
//   with_rows(fixed_columns, body, args...)
//                       the owner form: the rows of the filled rows of a
//                       FixedColumns.  A FixedColumns moves its storage to no
//                       other object and takes no row away, so the door has no
//                       gate of a writer of a HeapColumns.  A body or an
//                       argument that reaches a writer of the FixedColumns,
//                       also through an owner that holds it, such as a Box,
//                       does not compile, and temporary columns are refused
//   rows.size()         the count of the rows
//   rows.rows()         each BrandedIndex of the scope, in order
//   rows.try_row(raw)   Option<BrandedIndex<Brand>>: one compare.  A row from
//                       outside, such as an id of a plan, comes through it
//   rows.at(index<I>(), row)
//                       the element of column I at a row of the scope, with
//                       no check
//   rows.column(index<I>())
//                       the BrandedView of column I
// Each column of the scope is a BrandedView of one brand over one count, so a
// row past the count is no value, and each read of a row has no check.
//
// HeapColumns
//   size(), view()      the count, and the ColumnsView of the rows.  A
//                       ColumnsView of a temporary owner is refused
//   set_row(position, parts...)
//                       each element of the row at position becomes its part:
//                       one compare for the row.  No type holds the count, so
//                       a position at or past it ends the process, as set of a
//                       HeapArray does
//   A row goes into the columns as parts, not as a Record by value: a Record
//   goes through memory, and the wide load that reads it back stalls after
//   the narrow stores that built it (the store forward fails).  A new write
//   door of the columns takes parts too.
//   The default HeapColumns holds no row and no storage.  A move takes the
//   storage of each column, and the end gives it back.
//
// FixedColumns
//   size(), view()      the count of the filled rows, and their ColumnsView
//   append(row)         puts row after the last filled row, and gives the
//                       Index<N> of the row, or Full when the count is N: one
//                       compare
//   fill_tail(body)     the fill door: body gets a ViewMut of the free tail of
//                       each column, each of N - size() elements, with one
//                       fresh brand, and gives back the filled prefix of the
//                       tail of the first column.  The count grows by the
//                       count of that prefix, and the door gives that count.
//                       The body writes each element in its tail in place,
//                       so no Record of a row goes through memory
//   Each element of a FixedColumns holds a value from the start: the default
//   constructor value-initializes each column.  The columns lend their tails
//   in place, so a FixedColumns holds the one key of its frames (HolderKey of
//   foundation/core/KeyedMint.h).  It does not copy and does not move, and the
//   gate of the fill door refuses a body that reaches the key, so no body
//   opens a second door of the columns while it holds a tail.
//
// The fill door
//   Each filler of the tree gives back take_prefix_up_to(std::move(tail),
//   count), the first count elements of the tail of the first column.  The
//   door compares the start of the ViewMut that the body gives back with the
//   start of that tail, one compare for each fill: the body is code of the
//   caller.  Each tail has the one brand of the call, so each ViewMut of that
//   brand is a part of a tail.  A part that starts at the start of the tail of
//   the first column is a prefix of that tail, so the count stays at most N.
//   A part that starts at a different place, such as a window in the middle
//   of the tail, would count rows that the body did not fill, and it ends the
//   process.  A correct filler never reaches that exit, and a test of a
//   filler reaches the check at once.
//
// The key of the frames
//   ColumnsFrameKeyDoor gives the key of the frame doors of
//   foundation/core/Frame.h to HeapColumns and FixedColumns alone.  A
//   FixedColumns takes the run of each of its columns through it, to lend a
//   tail, and a HeapColumns takes the run of each column to write a row
//   after one compare.  HeapArray names the door as a friend, and the door
//   gives an array the storage of the allocation door whose elements
//   mint_heap_columns built.  A home owner row of utils/rule-table.txt keeps
//   the one definition of the door in this header.

#include <foundation/Brand.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Full.h>
#include <foundation/core/Index.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Record.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/TypeWalk.h>

#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

namespace foundation::core {

// The element of a column of a HeapColumns: an element of a HeapArray that
// moves with no throw and that a holder can drop.  A linear element would
// make the columns linear, and no door of the columns gives one back.
template <class T>
concept HeapColumnElement = OwnedElement<T> && std::is_nothrow_move_constructible_v<T> && DroppablePayload<T>;

// The columns of a HeapColumns: at least one column, each of a
// HeapColumnElement.
template <class... Ts>
concept HeapColumnSet = sizeof...(Ts) > 0 && (HeapColumnElement<Ts> && ...);

// The element of a column of a FixedColumns: an element of a FixedArray<T, N>
// that starts from its default constructor, moves and takes a move with no
// throw, and that a holder can drop.
template <class T, std::size_t N>
concept FixedColumnElement =
    OwnedElement<T> && ViewExtent<T, N> && std::is_nothrow_default_constructible_v<T>
    && std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T> && DroppablePayload<T>;

// The element type of column I of the columns Ts.
template <std::size_t I, class... Ts>
using column_element_t = ::foundation::reflect::pack_at_t<I, ::foundation::reflect::Pack<Ts...>>;

// The columns of a FixedColumns: a capacity that an Index proves, and at least
// one column, each of a FixedColumnElement.
template <std::size_t N, class... Ts>
concept FixedColumnSet = IndexCount<N> && sizeof...(Ts) > 0 && (FixedColumnElement<Ts, N> && ...);

template <class... Ts>
    requires HeapColumnSet<Ts...>
class HeapColumns;

template <std::size_t N, class... Ts>
    requires FixedColumnSet<N, Ts...>
class FixedColumns;

namespace detail {

// True for a Record whose parts are the columns of a HeapColumns.
template <class Row>
inline constexpr bool is_heap_column_row_ = false;
template <class... Ts>
inline constexpr bool is_heap_column_row_<Record<Ts...>> = HeapColumnSet<Ts...>;

// The HeapColumns of a Record of its parts.
template <class Row>
struct heap_columns_of_;
template <class... Ts>
struct heap_columns_of_<Record<Ts...>> {
    using type = HeapColumns<Ts...>;
};

// The fatal exit of a row write at a position at or past the count of the
// columns.  The text is built here, out of the line of the door.
[[noreturn]] CRUCIBLE_COLD inline void refuse_row_past_count_(std::size_t position, std::size_t count) noexcept {
    fatal("a row write at the position {} of columns of {} rows", position, count);
}

// The fatal exit of a fill whose body gave back a part of the tail that does
// not start at the first free row (the fill door).
[[noreturn]] CRUCIBLE_COLD inline void refuse_fill_prefix_() noexcept {
    fatal("the body of a fill gave back a part of the tail that does not start at the first free row: give "
          "take_prefix_up_to(std::move(tail), count)");
}

}  // namespace detail

// The HeapColumns that mint_heap_columns gives for fill: the columns of the
// parts of the Record that fill gives.
template <class Fill>
using heap_columns_t = typename detail::heap_columns_of_<std::invoke_result_t<Fill&, std::size_t>>::type;

// The arguments of mint_heap_columns: the allocation capability, and a fill
// that gives the Record of the row at each position with no throw.  Each part
// of the Record is a HeapColumnElement.  fill holds no linear value by value
// (ArmsHoldNoLinearValue of foundation/core/DoorGates.h): the mint calls it
// for each row and ends it, and a call is no consume.  The mint lends fill no
// borrow, so fill has no store gate.
template <class Marker, class Fill>
concept CanMintHeapColumns =
    AllocationCapability<Marker> && std::is_nothrow_invocable_v<Fill&, std::size_t>
    && detail::is_heap_column_row_<std::invoke_result_t<Fill&, std::size_t>> && ArmsHoldNoLinearValue<Fill>;

// The mint of a HeapColumns.  HeapColumns names it as a friend, and this
// header defines it after HeapColumns.
template <class... Refused, class Marker, class Fill>
    requires(sizeof...(Refused) == 0) && CanMintHeapColumns<Marker, Fill>
[[nodiscard]] heap_columns_t<Fill> mint_heap_columns(Marker allocation, std::size_t count, Fill fill) noexcept;

// The door of the columns to the key of the frame doors (the doors of the
// owners above foundation/core/Frame.h).  Its members are private, and
// HeapColumns and FixedColumns are its friends.  The invariants: a column
// owner reads the run of an array of its own only to lend the tail of a
// FixedColumns to a fill body, or to write a row of a HeapColumns at a
// position that one compare proved.  HeapArray names the door as a friend,
// and the door gives an array only the storage of the allocation door whose
// elements mint_heap_columns built.  A home owner row of utils/rule-table.txt
// keeps this definition in this header.
class ColumnsFrameKeyDoor final : ::foundation::NoObject<ColumnsFrameKeyDoor> {
    template <class... Ts>
        requires HeapColumnSet<Ts...>
    friend class HeapColumns;
    template <std::size_t N, class... Ts>
        requires FixedColumnSet<N, Ts...>
    friend class FixedColumns;

    // The key of the frame doors, for the runs of the columns of an owner.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }

    // The array of the storage at first, whose count elements the mint built.
    // The storage came from allocate_heap_elements_ with the count and the
    // alignment of the element, so the array gives it back with the layout of
    // that count.  count is above zero, and first is not null.
    template <class T>
    [[nodiscard]] CRUCIBLE_INLINE static HeapArray<T> take_storage_(T* first, std::size_t count) noexcept {
        HeapArray<T> array{};
        array.state_ = detail::owner::HeapArrayState<T, alignof(T)>{first, count};
        return array;
    }
};

// The View of the const elements of each column of one owner, all of one
// count.  Only an owner of columns builds one, so the counts are equal.  A
// ColumnsView copies, as a View does, and it borrows the columns of its
// owner.
template <class... Ts>
    requires(sizeof...(Ts) > 0) && (ViewElement<Ts> && ...)
class ColumnsView final {
    Record<View<Ts const>...> columns_;

    template <class... Us>
        requires HeapColumnSet<Us...>
    friend class HeapColumns;
    template <std::size_t N, class... Us>
        requires FixedColumnSet<N, Us...>
    friend class FixedColumns;

    constexpr explicit ColumnsView(Record<View<Ts const>...> columns) noexcept : columns_{columns} {}

public:
    // The count of the rows, the count of each column.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return columns_.at(index<0>()).size(); }

    // The View of column I.  It has no brand, so an index of a scope proves
    // nothing about it.
    template <std::size_t I>
        requires(I < sizeof...(Ts))
    [[nodiscard]] constexpr View<column_element_t<I, Ts...> const> column(StaticIndex<I>) const noexcept {
        return columns_.at(index<I>());
    }
};

// A body of the rows of a scope that reaches, through its captures, no writer
// of a HeapColumns of the types of the columns (ReachesNoWriterOf of
// foundation/core/TypeWalk.h), and no erased object (ReachesNoErasedObject of
// foundation/core/Frame.h).  A HeapColumns takes new storage through a move or
// an assignment, so a writer of it in the body could free the storage that the
// rows name.  The gate judges by type, as the read frame of a Box does: it
// also refuses a writer of a different HeapColumns of the same types.  A
// FixedColumns neither moves nor takes fewer rows, so its rows need no gate.
// A body that ends the owner of a FixedColumns, such as its Box, through a
// second name is the route of a deliberate author, and the read frame of a
// Box refuses a writer of the Box in its body.
template <class Body, class... Ts>
concept ReachesNoColumnsWriter =
    ReachesNoErasedObject<Body>
    && (!HeapColumnSet<Ts...> || ReachesNoWriterOf<std::remove_cvref_t<Body>, HeapColumns<Ts...>>);

// An argument of with_rows that gives the body no writer of a HeapColumns of
// the types of the columns, and no erased object.  The body gets the argument
// with its value category, so an argument that is not const is itself a place
// that the body can write (HoldsNoWriterOf), and a const argument gives what
// it reaches alone (ReachesNoWriterOf), as an argument of the read frame of a
// Box does (GivesNoBoxWriter of foundation/core/Ref.h).
template <class Arg, class... Ts>
concept GivesNoColumnsWriter = ReachesNoErasedObject<Arg>
                            && (!HeapColumnSet<Ts...>
                                || (std::is_const_v<std::remove_reference_t<Arg>>
                                    && ReachesNoWriterOf<std::remove_cvref_t<Arg>, HeapColumns<Ts...>>)
                                || (!std::is_const_v<std::remove_reference_t<Arg>>
                                    && HoldsNoWriterOf<std::remove_cvref_t<Arg>, HeapColumns<Ts...>>));

// The call of a body of the rows of a scope: the body takes the rows of the
// brand and then each argument with its value category with no throw, passes
// the gates of a frame body (FrameGates of foundation/core/DoorGates.h), and
// gives a value that does not hold the brand, as the body of
// mint_branded_scope does.  The store gate reads the captures of the body
// alone, as the read frame of a Box with arguments does.
template <class Body, class Brand, class Rows, class... Args>
concept ReadsRows = ::foundation::brand::IsBrand<Brand> && std::is_nothrow_invocable_v<Body&&, Rows, Args...>
                 && FrameGates<Body> && !std::is_void_v<std::invoke_result_t<Body&&, Rows, Args...>>
                 && !detail::names_brand(^^std::invoke_result_t<Body&&, Rows, Args...>, ^^Brand);

// The scope door of the rows of a ColumnsView.  ColumnRows names it as a
// friend, and this header defines it after ColumnRows.  The gate: a body of
// ReadsRows, and no writer of the columns in the body (ReachesNoColumnsWriter)
// or in an argument (GivesNoColumnsWriter).  The door takes the types of the
// columns and the arguments as two lists, so the gate is written out here and
// in each twin.
template <class... Refused, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0 && ReadsRows<Body, Fresh, ColumnRows<Fresh, Ts...>, Args...>
             && ReachesNoColumnsWriter<Body, Ts...> && (GivesNoColumnsWriter<Args, Ts...> && ...))
[[nodiscard]] CRUCIBLE_INLINE constexpr auto with_rows(ColumnsView<Ts...> view, Body&& body, Args&&... args) noexcept;

// A body of the rows of a FixedColumns that reaches, through its captures, no
// writer of a FixedColumns of the types and the capacity of the columns
// (ReachesNoWriterOf of foundation/core/TypeWalk.h), and no erased object.  A
// writer of the columns, or of an owner that holds them by value, such as a
// Box or an Option of a class that holds them, could end the columns while
// the rows name their storage: a reset of the owner, or a placement new on
// the columns.  The walk reaches the columns through such an owner, so the
// gate refuses its writer too.  The gate judges by type, as the gate of the
// view form does.
template <class Body, std::size_t N, class... Ts>
concept ReachesNoFixedColumnsWriter =
    ReachesNoErasedObject<Body> && ReachesNoWriterOf<std::remove_cvref_t<Body>, FixedColumns<N, Ts...>>;

// An argument of the owner form of with_rows that gives the body no writer of
// a FixedColumns of the types and the capacity of the columns, and no erased
// object.  An argument that is not const is itself a place that the body can
// write (HoldsNoWriterOf), and a const argument gives what it reaches alone
// (ReachesNoWriterOf), as for GivesNoColumnsWriter.
template <class Arg, std::size_t N, class... Ts>
concept GivesNoFixedColumnsWriter = ReachesNoErasedObject<Arg>
                                 && ((std::is_const_v<std::remove_reference_t<Arg>>
                                      && ReachesNoWriterOf<std::remove_cvref_t<Arg>, FixedColumns<N, Ts...>>)
                                     || (!std::is_const_v<std::remove_reference_t<Arg>>
                                         && HoldsNoWriterOf<std::remove_cvref_t<Arg>, FixedColumns<N, Ts...>>));

// The scope door of the rows of a FixedColumns (the owner form of
// with_rows).  ColumnRows names it as a friend, and this header defines it
// after FixedColumns.  The gate: a body of ReadsRows, and no writer of a
// FixedColumns of the columns in the body (ReachesNoFixedColumnsWriter) or in
// an argument (GivesNoFixedColumnsWriter).  The door takes the owner, so it
// knows that the rows are the rows of a FixedColumns, and it has no gate of a
// writer of a HeapColumns (the owner form).
template <class... Refused, std::size_t N, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0 && ReadsRows<Body, Fresh, ColumnRows<Fresh, Ts...>, Args...>
             && ReachesNoFixedColumnsWriter<Body, N, Ts...> && (GivesNoFixedColumnsWriter<Args, N, Ts...> && ...))
[[nodiscard]] CRUCIBLE_INLINE constexpr auto with_rows(FixedColumns<N, Ts...> const& columns, Body&& body,
                                                       Args&&... args) noexcept;

// The rows of one scope over the columns of a ColumnsView: one BrandedView of
// each column, each with the brand of the scope.  The columns have one count,
// so an index that the scope proves below the count of one column is below
// the count of each, and each read of a row has no check.  Only with_rows
// builds the rows, with the fresh brand of its instance, and this class is
// the friend of BrandedView that builds the BrandedView of each column.  A
// caller can name the type, and the constructor stays private.  A home owner
// row of utils/rule-table.txt keeps this definition in this header.
template <::foundation::brand::IsBrand Brand, class... Ts>
class ColumnRows final {
    Record<BrandedView<Ts const, Brand>...> columns_;

    template <class... Refused, class... Us, class Body, class... Args, ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0 && ReadsRows<Body, Fresh, ColumnRows<Fresh, Us...>, Args...>
                 && ReachesNoColumnsWriter<Body, Us...> && (GivesNoColumnsWriter<Args, Us...> && ...))
    friend constexpr auto with_rows(ColumnsView<Us...> view, Body&& body, Args&&... args) noexcept;
    template <class... Refused, std::size_t M, class... Us, class Body, class... Args,
              ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0 && ReadsRows<Body, Fresh, ColumnRows<Fresh, Us...>, Args...>
                 && ReachesNoFixedColumnsWriter<Body, M, Us...> && (GivesNoFixedColumnsWriter<Args, M, Us...> && ...))
    friend constexpr auto with_rows(FixedColumns<M, Us...> const& columns, Body&& body, Args&&... args) noexcept;

    // The BrandedView of each column of view, with the brand of the scope.
    template <std::size_t... Is>
    [[nodiscard]] static constexpr Record<BrandedView<Ts const, Brand>...>
    brand_columns_(ColumnsView<Ts...> view, std::index_sequence<Is...> /*positions*/) noexcept {
        return {BrandedView<Ts const, Brand>{view.column(index<Is>())}...};
    }

    constexpr explicit ColumnRows(ColumnsView<Ts...> view) noexcept
        : columns_{brand_columns_(view, std::index_sequence_for<Ts...>{})} {}

public:
    // The count of the rows, which never changes.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return columns_.at(index<0>()).size(); }

    // Each row of the scope, in order: the loop
    // `for (BrandedIndex<Brand> row : rows.rows())`.
    [[nodiscard]] constexpr BrandedIndexRange<Brand> rows() const noexcept { return columns_.at(index<0>()).indices(); }

    // The row raw of the scope, or no value when raw is not below the count.
    // One compare.
    [[nodiscard]] constexpr Option<BrandedIndex<Brand>> try_row(std::size_t raw) const noexcept {
        return columns_.at(index<0>()).index(raw);
    }

    // The element of column I at a row of the scope, with no check.  The
    // element lives in the owner of the columns, not in the rows.
    template <std::size_t I>
        requires(I < sizeof...(Ts))
    [[nodiscard]] constexpr column_element_t<I, Ts...> const& at(StaticIndex<I>,
                                                                 BrandedIndex<Brand> row) const noexcept {
        return columns_.at(index<I>()).at(row);
    }

    // The BrandedView of column I, with the brand of the scope.
    template <std::size_t I>
        requires(I < sizeof...(Ts))
    [[nodiscard]] constexpr BrandedView<column_element_t<I, Ts...> const, Brand> column(StaticIndex<I>) const noexcept {
        return columns_.at(index<I>());
    }
};

// Calls body with the rows of view, with the fresh brand of the instance of
// the door, and then with each argument with its value category, and gives
// the result of body.  A body that writes state of its caller, such as the
// state of a stage, takes that state as an argument and not as a capture, as
// a body of the read frame of a Box with arguments does.  The owner of view
// proved one count for each column, so the door has no check.  The pack
// refuses each explicit argument, so no caller names the brand.
template <class... Refused, class... Ts, class Body, class... Args, ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0 && ReadsRows<Body, Fresh, ColumnRows<Fresh, Ts...>, Args...>
             && ReachesNoColumnsWriter<Body, Ts...> && (GivesNoColumnsWriter<Args, Ts...> && ...))
CRUCIBLE_INLINE constexpr auto with_rows(ColumnsView<Ts...> view, Body&& body, Args&&... args) noexcept {
    return static_cast<Body&&>(body)(ColumnRows<Fresh, Ts...>{view}, static_cast<Args&&>(args)...);
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <class... Refused, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0)
             && LinearBody<Body> && std::is_invocable_v<Body&&, ColumnRows<Fresh, Ts...>, Args...>
void with_rows(ColumnsView<Ts...> view, Body&& body, Args&&... args) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that can store a borrow outside the scope binds to this overload, so
// the refusal gives its reason (StoringBody of foundation/core/DoorGates.h).
template <class... Refused, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0)
             && StoringBody<Body> && std::is_invocable_v<Body&&, ColumnRows<Fresh, Ts...>, Args...>
void with_rows(ColumnsView<Ts...> view, Body&& body, Args&&... args) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A body or an argument that reaches a writer of the columns, or an erased
// object, binds to this overload (ReachesNoColumnsWriter,
// GivesNoColumnsWriter).  The test of the reach comes first, so the twin
// reads no call of a body that passes it.
template <class... Refused, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0)
             && (!(ReachesNoColumnsWriter<Body, Ts...> && (GivesNoColumnsWriter<Args, Ts...> && ...)))
             && ReadsRows<Body, Fresh, ColumnRows<Fresh, Ts...>, Args...>
void with_rows(ColumnsView<Ts...> view, Body&& body, Args&&... args) =
    delete("a body or an argument of the rows of a scope reaches a writer of a HeapColumns of the types of the "
           "columns, or an erased object, so code in the body could give the columns new storage while the rows "
           "name the old storage: give the body the columns as const, and write them before or after the scope");

// The columns of one count on the heap: one HeapArray for each column.  The
// mint gives each column the same count, and no door changes a count, so the
// count of the first column is the count of each.  A HeapColumns owns its
// columns alone, so it moves between threads as its elements do
// (foundation/Transfer.h).
template <class... Ts>
    requires HeapColumnSet<Ts...>
class [[nodiscard]][[= ::foundation::transfer::by_arguments{}]] HeapColumns final {
    Record<HeapArray<Ts>...> columns_{};

    template <class... Refused, class Marker, class Fill>
        requires(sizeof...(Refused) == 0) && CanMintHeapColumns<Marker, Fill>
    friend heap_columns_t<Fill> mint_heap_columns(Marker allocation, std::size_t count, Fill fill) noexcept;

    constexpr explicit HeapColumns(Record<HeapArray<Ts>...>&& columns) noexcept
        : columns_{static_cast<Record<HeapArray<Ts>...>&&>(columns)} {}

    // The bytes of the storage of the column of T.
    template <class T>
    using StorageBytes = std::byte*;

    // Starts the row at position from one call of fill: each part starts in
    // the bytes of its column at the offset of the position, and the door
    // gives the address of each part.  The allocation door bounds the count,
    // so the offset does not wrap.  Complexity: O(1), and the cost of fill.
    template <class Fill, std::size_t... Is>
    CRUCIBLE_INLINE static Record<Ts*...> start_row_(Record<StorageBytes<Ts>...> const& storage, std::size_t position,
                                                     Fill& fill, std::index_sequence<Is...> /*positions*/) noexcept {
        Record<Ts...> row = fill(position);
        return {::new(static_cast<void*>(storage.at(index<Is>()) + position * sizeof(Ts)))
                    Ts(static_cast<Ts&&>(row.at(index<Is>())))...};
    }

    // count rows from one call of fill for each row, in the order of the
    // positions.  Each column takes its storage from the allocation door
    // first, and each part of a row starts in its place with no move after
    // it.  The first row gives the address of the first element of each
    // column, and the storage of each column then goes to its HeapArray.  No
    // array names the storage before the last row, so no code of an element
    // finds a column with a part of its rows.  Complexity: one allocation for
    // each column, and O(count) calls of fill.
    template <class Fill, std::size_t... Is>
    [[nodiscard]] static HeapColumns build_(std::size_t count, Fill& fill,
                                            std::index_sequence<Is...> positions) noexcept {
        if (count == 0) {
            return HeapColumns{};
        }
        Record<StorageBytes<Ts>...> const storage{
            static_cast<std::byte*>(detail::allocate_heap_elements_<Ts, alignof(Ts)>(count))...};
        Record<Ts*...> const firsts = start_row_(storage, 0, fill, positions);
        for (std::size_t position = 1; position != count; ++position) {
            static_cast<void>(start_row_(storage, position, fill, positions));
        }
        return HeapColumns{
            Record<HeapArray<Ts>...>{ColumnsFrameKeyDoor::take_storage_<Ts>(firsts.at(index<Is>()), count)...}};
    }

    // Moves each part into the element of its column at position, below the
    // count.  The assignment of each element runs no code of a caller
    // (AssignRunsCode of foundation/core/Owner.h), so no code reaches the
    // columns while a row is half written.
    template <std::size_t... Is>
    CRUCIBLE_INLINE constexpr void write_row_(std::size_t position, std::index_sequence<Is...> /*positions*/,
                                              Ts&&... parts) noexcept {
        detail::FrameKey const key = ColumnsFrameKeyDoor::key_();
        ((first_of_(detail::BaseLayerRead{}, frame_run_(key, columns_.at(index<Is>())))[position] =
              static_cast<Ts&&>(parts)),
         ...);
    }

public:
    // The row of the columns, as fill of the mint gives it.
    using row_type = Record<Ts...>;

    // The columns of no row: no storage.
    constexpr HeapColumns() noexcept = default;

    // A move takes the storage of each column and leaves the source with no
    // row.
    constexpr HeapColumns(HeapColumns&&) noexcept = default;
    constexpr HeapColumns& operator=(HeapColumns&&) noexcept = default;
    HeapColumns(HeapColumns const&) = delete("a HeapColumns owns its columns alone: a copy would free them two times");
    HeapColumns&
    operator=(HeapColumns const&) = delete("a HeapColumns owns its columns alone: a copy would free them two times");
    ~HeapColumns() = default;

    // The count of the rows.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return columns_.at(index<0>()).size(); }

    // The View of each column, for with_rows.  The View of a temporary
    // HeapColumns would dangle at the end of the full expression, so the
    // twin refuses it.
    [[nodiscard]] constexpr ColumnsView<Ts...> view() const& noexcept {
        return view_(std::index_sequence_for<Ts...>{});
    }
    void view() const&& = delete("a ColumnsView of a temporary HeapColumns dangles at the end of the full expression: "
                                 "name the columns first");

    // Each element of the row at position becomes its part, after one compare
    // of position with the count.  No type holds the count, so a position at
    // or past it ends the process, as set of a HeapArray does.  A row from
    // outside goes through try_row of a scope first.  The door takes the
    // parts one by one and not a Record of the row: each part then comes in
    // registers and is stored one time, where a Record in memory is read back
    // with loads wider than the stores that built it, and the store forward
    // of each such load fails.  Complexity: O(1).
    CRUCIBLE_INLINE constexpr void set_row(std::size_t position, Ts... parts) & noexcept
        requires(std::is_nothrow_move_assignable_v<Ts> && ...) && ((!AssignRunsCode<Ts>) && ...)
    {
        if (position >= size()) [[unlikely]] {
            detail::refuse_row_past_count_(position, size());
        }
        write_row_(position, std::index_sequence_for<Ts...>{}, static_cast<Ts&&>(parts)...);
    }
    void set_row(std::size_t position, Ts... parts) && =
        delete("a row write into a temporary HeapColumns writes storage that the full expression frees");
    void set_row(std::size_t position, Ts... parts) const& = delete("a const HeapColumns has no writer of its rows");

private:
    template <std::size_t... Is>
    [[nodiscard]] constexpr ColumnsView<Ts...> view_(std::index_sequence<Is...> /*positions*/) const noexcept {
        return ColumnsView<Ts...>{Record<View<Ts const>...>{columns_.at(index<Is>()).view()...}};
    }
};

// count rows, the row at each position from one call of fill(position).  The
// allocation capability comes first, so each allocation shows at its call.
// The types of the columns are the parts of the Record that fill gives.
// Complexity: one allocation for each column, and O(count) calls of fill.
template <class... Refused, class Marker, class Fill>
    requires(sizeof...(Refused) == 0) && CanMintHeapColumns<Marker, Fill>
heap_columns_t<Fill> mint_heap_columns(Marker /*allocation*/, std::size_t count, Fill fill) noexcept {
    using Columns = heap_columns_t<Fill>;
    return Columns::build_(count, fill, std::make_index_sequence<std::invoke_result_t<Fill&, std::size_t>::size()>{});
}

// A fill that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <class... Refused, class Marker, class Fill>
    requires(sizeof...(Refused) == 0)
             && AllocationCapability<Marker> && std::is_nothrow_invocable_v<Fill&, std::size_t> && LinearBody<Fill>
void mint_heap_columns(Marker allocation, std::size_t count, Fill fill) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// The columns of at most N rows in the object itself: one FixedArray<T, N>
// for each column, and the count of the filled rows in one word.  Each
// element holds a value from the default constructor, and a row at or past
// the count is free.  The columns lend their free tails in place, so the
// object holds the one key of its frames (the fill door).
template <std::size_t N, class... Ts>
    requires FixedColumnSet<N, Ts...>
class [[nodiscard]][[= loan_key_mark{}]] FixedColumns final {
    using Word = detail::IndexWord<N>;

    // The element of column I, and the element of the first column, whose
    // filled prefix a fill body gives back.
    template <std::size_t I>
    using Column = column_element_t<I, Ts...>;
    using First = Column<0>;

    // The brand of the key of the columns (the holder key).  It is private,
    // so no code outside the columns names the type of the key.
    using key_brand = typename HolderKey<FixedColumns>::brand;

    Record<FixedArray<Ts, N>...> columns_{};
    // The count of the filled rows, at most N.
    Word count_ = 0;
    // The one key of the frames of the columns.  It is empty, so it takes no
    // byte, and it does not copy or move, so the columns do neither.
    [[no_unique_address]] HolderKey<FixedColumns> key_{};

    // The body of a fill: it takes the tail of each column with no throw, and
    // gives back a ViewMut of the element of the first column with the brand
    // of the fill.
    template <class Body, class Fresh>
    static constexpr bool is_fill_body_ =
        std::is_nothrow_invocable_v<Body&&, ViewMut<Ts, Fresh>...>
        && std::is_same_v<std::invoke_result_t<Body&&, ViewMut<Ts, Fresh>...>, ViewMut<First, Fresh>>;

    // The View of the free tail of column I: the N - count elements from
    // count.  The count is at most N, so the window fits, and the optimizer
    // removes the test of the Option.
    template <std::size_t I>
    [[nodiscard]] constexpr View<Column<I>> tail_run_(detail::FrameKey const& key, std::size_t count) noexcept {
        View<Column<I>> const run{frame_run_(key, columns_.at(index<I>()))};
        return run.window(count, N - count).expect("the count of the rows is at most N, so the tail fits the column");
    }

    // Calls body with the ViewMut of the free tail of each column, and gives
    // its result.
    template <class Fresh, class Body, std::size_t... Is>
    [[nodiscard]] constexpr ViewMut<First, Fresh> lend_tails_(Body&& body, detail::FrameKey const& key,
                                                              std::size_t count,
                                                              std::index_sequence<Is...> /*positions*/) noexcept {
        return static_cast<Body&&>(body)(ViewMut<Ts, Fresh>{key, tail_run_<Is>(key, count)}...);
    }

    // Moves each part of row into the element of its column at a free row.
    template <std::size_t... Is>
    constexpr void put_row_(Index<N> at, Record<Ts...>& row, std::index_sequence<Is...> /*positions*/) noexcept {
        (columns_.at(index<Is>()).set(at, static_cast<Ts&&>(row.at(index<Is>()))), ...);
    }

    template <std::size_t... Is>
    [[nodiscard]] constexpr ColumnsView<Ts...> view_(std::index_sequence<Is...> /*positions*/) const noexcept {
        std::size_t const count = size();
        return ColumnsView<Ts...>{Record<View<Ts const>...>{columns_.at(index<Is>()).view().prefix_up_to(count)...}};
    }

public:
    // The row of the columns, as append takes it.
    using row_type = Record<Ts...>;

    // The count of rows that the columns hold at most.
    static constexpr std::size_t capacity = N;

    // The columns of no filled row: each element value-initialized.
    constexpr FixedColumns() noexcept = default;

    // The count of the filled rows, at most N.
    [[nodiscard]] constexpr std::size_t size() const noexcept {
        std::size_t const count = count_;
        [[assume(count <= N)]];
        return count;
    }

    // The View of the filled rows of each column, for with_rows.  The View of
    // a temporary FixedColumns would dangle at the end of the full
    // expression, so the twin refuses it.
    [[nodiscard]] constexpr ColumnsView<Ts...> view() const& noexcept {
        return view_(std::index_sequence_for<Ts...>{});
    }
    void view() const&& = delete("a ColumnsView of a temporary FixedColumns dangles at the end of the full "
                                 "expression: name the columns first");

    // Puts row after the last filled row, and gives the index of the row, or
    // Full when the columns hold N rows.  One compare.  Complexity: O(1).
    [[nodiscard]] constexpr Result<Index<N>, Full<Record<Ts...>>> append(Record<Ts...> row) & noexcept {
        if (count_ == N) [[unlikely]] {
            return err(Full<Record<Ts...>>{});
        }
        // The compare above bounds the count, so the check of the index
        // costs no instruction.
        Index<N> const at = Index<N>::check(count_).expect("a count below N is an index below N");
        put_row_(at, row, std::index_sequence_for<Ts...>{});
        count_ = static_cast<Word>(count_ + Word{1});
        return at;
    }
    void append(Record<Ts...> row) && = delete("an append into temporary columns puts a row into an object that the "
                                               "full expression ends");

    // The fill door: body gets the ViewMut of the free tail of each column,
    // with the fresh brand of the instance of the door, and gives back the
    // filled prefix of the tail of the first column, as
    // take_prefix_up_to(std::move(tail), count).  The count grows by the
    // count of the prefix, and the door gives that count.  One compare of the
    // start of the prefix with the start of the tail checks the body (the fill
    // door).  The gate refuses a body that reaches the key of the columns or
    // an erased object, so no code of the body opens a second door of the
    // columns.  Complexity: O(1), and the cost of body.
    template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires(sizeof...(Refused) == 0) && is_fill_body_<Body, Fresh> && FrameGates<Body>
             && ReachesNoLoanKey<Body, key_brand> && ReachesNoErasedObject<Body>
    std::size_t fill_tail(Body&& body) & noexcept {
        std::size_t const count = size();
        detail::FrameKey const key = ColumnsFrameKeyDoor::key_();
        First const* const start = first_of_(detail::BaseLayerRead{}, tail_run_<0>(key, count));
        ViewMut<First, Fresh> const filled =
            lend_tails_<Fresh>(static_cast<Body&&>(body), key, count, std::index_sequence_for<Ts...>{});
        if (first_of_(detail::BaseLayerRead{}, filled) != start) [[unlikely]] {
            detail::refuse_fill_prefix_();
        }
        // The prefix starts at the start of the tail of the first column, and
        // each ViewMut of the brand of the fill is a part of a tail, so the
        // prefix holds at most N - count elements.
        std::size_t const added = filled.size();
        count_ = static_cast<Word>(count + added);
        return added;
    }

    // A body that holds a linear value by value binds to this overload, so the
    // refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
    template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires(sizeof...(Refused) == 0) && LinearBody<Body>
    void fill_tail(Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // A body that can store a borrow outside the fill binds to this overload
    // (StoringBody of foundation/core/DoorGates.h).
    template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires(sizeof...(Refused) == 0) && StoringBody<Body>
    void fill_tail(Body&& body) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // A body that reaches the key of the columns binds to this overload.
    template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires(sizeof...(Refused) == 0) && FrameGates<Body> && (!ReachesNoLoanKey<Body, key_brand>)
    void fill_tail(Body&& body) & = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);

    // A body that reaches an erased object binds to this overload.
    template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires(sizeof...(Refused) == 0)
                 && FrameGates<Body> && ReachesNoLoanKey<Body, key_brand> && (!ReachesNoErasedObject<Body>)
    void fill_tail(Body&& body) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);

    template <class Body>
    void fill_tail(Body&& body) && = delete("a fill of temporary columns lends tails that the full expression ends");
};

// The owner form of with_rows: body gets the rows of the filled rows of
// columns, with the fresh brand of the instance of the door, and then each
// argument with its value category, and the door gives the result of body.
// A FixedColumns has no door that moves its storage or takes rows away: it
// does not copy and does not move, and append and fill_tail only add rows
// past the count.  So no writer of a HeapColumns can free the rows, and the
// door has no gate of one.  But the columns end with their owner, and C++
// can end them in place: a reset of a Box or an Option that holds them, or a
// placement new on them, through a second name that the body or an argument
// reaches.  So the gate refuses a body or an argument that reaches a writer
// of a FixedColumns of the types and the capacity of the columns, also
// through such an owner (ReachesNoFixedColumnsWriter,
// GivesNoFixedColumnsWriter).  The gate judges by type, so it also refuses a
// writer of the same columns that only appends: append before or after the
// scope.
template <class... Refused, std::size_t N, class... Ts, class Body, class... Args, ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0 && ReadsRows<Body, Fresh, ColumnRows<Fresh, Ts...>, Args...>
             && ReachesNoFixedColumnsWriter<Body, N, Ts...> && (GivesNoFixedColumnsWriter<Args, N, Ts...> && ...))
CRUCIBLE_INLINE constexpr auto with_rows(FixedColumns<N, Ts...> const& columns, Body&& body, Args&&... args) noexcept {
    return static_cast<Body&&>(body)(ColumnRows<Fresh, Ts...>{columns.view()}, static_cast<Args&&>(args)...);
}

// The rows of temporary columns would end with the full expression.
template <class... Refused, std::size_t N, class... Ts, class Body, class... Args>
void with_rows(FixedColumns<N, Ts...> const&& columns, Body&& body, Args&&... args) =
    delete("the rows of temporary columns end with the full expression: name the columns first");

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <class... Refused, std::size_t N, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0)
             && LinearBody<Body> && std::is_invocable_v<Body&&, ColumnRows<Fresh, Ts...>, Args...>
void with_rows(FixedColumns<N, Ts...> const& columns, Body&& body,
               Args&&... args) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that can store a borrow outside the scope binds to this overload, so
// the refusal gives its reason (StoringBody of foundation/core/DoorGates.h).
template <class... Refused, std::size_t N, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0)
             && StoringBody<Body> && std::is_invocable_v<Body&&, ColumnRows<Fresh, Ts...>, Args...>
void with_rows(FixedColumns<N, Ts...> const& columns, Body&& body,
               Args&&... args) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A body or an argument that reaches a writer of the columns, or an erased
// object, binds to this overload (ReachesNoFixedColumnsWriter,
// GivesNoFixedColumnsWriter).  The test of the reach comes first, so the twin
// reads no call of a body that passes it.
template <class... Refused, std::size_t N, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0)
             && (!(ReachesNoFixedColumnsWriter<Body, N, Ts...> && (GivesNoFixedColumnsWriter<Args, N, Ts...> && ...)))
             && ReadsRows<Body, Fresh, ColumnRows<Fresh, Ts...>, Args...>
void with_rows(FixedColumns<N, Ts...> const& columns, Body&& body, Args&&... args) =
    delete("a body or an argument of the rows of a FixedColumns reaches a writer of a FixedColumns of the types of the "
           "columns, or an erased object, so code in the body could end the columns, through a reset of their owner "
           "or a placement new, while the rows name their storage: give the body the columns and their owner as "
           "const, and write them before or after the scope");

}  // namespace foundation::core
