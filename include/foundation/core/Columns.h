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
//   mint_heap_columns(alloc, count, inits...)
//                       count rows, with one init for each column.  The
//                       element of column I at each position starts in its
//                       place from one call of init I at that position, so
//                       each element takes one write and no object of a row
//                       exists outside the columns.  The type of a column is
//                       the type that its init gives.  A count of zero
//                       allocates nothing.
//   try_mint_heap_columns(alloc, count, inits...)
//                       the same rows, for a count from data outside the
//                       program, or the AllocError of the first column that
//                       the allocation door refuses (the fallible doors of
//                       foundation/alloc/Layout.h).  The columns before it
//                       give their storage back, no later column takes
//                       storage, and no init runs
//   mint_heap_columns_in_runs<RunRows>(alloc, count, after_run, inits...)
//                       the same rows, built RunRows rows at a time.  Each run
//                       of rows stands in each column before after_run(end)
//                       gets the count of the built rows, and the next run
//                       starts after that call.  So a caller that copies its
//                       rows out of an owner in chunks frees each chunk there,
//                       and the pages of the columns fill as those of the
//                       owner go.  The last run can be shorter.  A count of
//                       zero calls nothing
//   try_mint_heap_columns_in_runs<RunRows>(alloc, count, after_run, inits...)
//                       the same rows, or the AllocError of the first refused
//                       column.  Then no init and no after_run ran, so the
//                       owner of the rows still holds them
//   Order of the calls: the mint builds the columns one after the other.  It
//   calls the first init for each position in order, then the second init for
//   each position, and so on.  So an init only reads: the mint calls it as a
//   const object, and the gate refuses an init that reaches a place that it
//   could write (Shareable of foundation/Transfer.h).  A producer that
//   computes the parts of a row together, such as a decoder with a cursor,
//   mints constant columns and writes each row with set_row in one pass.
//
// Rows
//   with_rows(view, body, args...)
//                       body gets the rows of the ColumnsView, with the fresh
//                       brand of the instance of the door, and then each
//                       argument with its value category, and the door gives
//                       the result of body.  The result must not hold the
//                       brand, as for mint_branded_scope of
//                       foundation/core/Branded.h.  A body writes state of its
//                       caller through a capture or an argument, and the state
//                       can keep no borrow of a local of the body
//                       (LentArgument of foundation/core/CaptureStore.h)
//   A body or an argument that reaches a writer of a HeapColumns or of a
//   FixedColumns of the types of the columns does not compile: it could free or
//   write the storage that the rows name.
//   with_rows(fixed_columns, body, args...)
//                       the owner form: the rows of the filled rows of a
//                       FixedColumns.  A FixedColumns moves its storage to no
//                       other object and ends no element, so the door has no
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
//   the narrow stores that built it (the store forward fails).  No door of
//   the columns takes or gives a Record of a row, and a new write door of
//   the columns takes parts too.
//   The default HeapColumns holds no row and no storage.  A move takes the
//   storage of each column, and the end gives it back.
//
// FixedColumns
//   size(), view()      the count of the filled rows, and their ColumnsView
//   append(parts...)    puts the parts of a row after the last filled row, and
//                       gives the Index<N> of the row, or Full when the count
//                       is N: one compare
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
//   after one compare.  HeapArray and FreshHeapElements name the door as a
//   friend: the door takes the fresh storage of a column from its token, and
//   it gives an array that storage after mint_heap_columns built each
//   element.  A home owner row of utils/rule-table.txt keeps the one
//   definition of the door in this header.

#include <foundation/Brand.h>
#include <foundation/Linear.h>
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
#include <foundation/core/ScopeMint.h>
#include <foundation/core/Storage.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/core/WholeMove.h>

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

// The columns on the heap.  Place is Alloc, or the word of a member that tells when the
// columns end (the owner of a member of foundation/core/Storage.h).  A pack takes each
// argument after it, so the place comes first, and the name HeapColumns gives the columns
// of a function.
template <OwnerPlace Place, class... Ts>
    requires HeapColumnSet<Ts...> && std::same_as<detail::block_place_t<Place>, Alloc>
class HeapColumnsOf;
template <class... Ts>
using HeapColumns = HeapColumnsOf<HandedOn, Ts...>;

template <std::size_t N, class... Ts>
    requires FixedColumnSet<N, Ts...>
class FixedColumns;

namespace detail {

// True when each init, called as a const object with a position, gives the
// element of a column of a HeapColumns with no throw.  The result is the
// element and not a type that converts to it, so the mint builds each element
// from it in place, with no copy and no move.
template <class... Inits>
inline constexpr bool gives_heap_columns_ = false;
template <class... Inits>
    requires(::foundation::linear::LentNothrowCall<Inits const&, std::size_t> && ...)
inline constexpr bool gives_heap_columns_<Inits...> =
    HeapColumnSet<::foundation::linear::lent_result_t<Inits const&, std::size_t>...>;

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

// The HeapColumns that mint_heap_columns gives for its inits: one column for
// each init, of the element that the init gives.
template <class... Inits>
using heap_columns_t = HeapColumns<::foundation::linear::lent_result_t<Inits const&, std::size_t>...>;

// An init of a column that only reads: two threads could call it through a
// reference to const at the same time (Shareable of foundation/Transfer.h).
// So it reaches no place that it could write: a capture by a reference to an
// object that is not const, a pointer, or a mutable member refuses it, unless
// two threads can write the object, as they can write an atomic cell.  The
// mint builds column after column, so an init that wrote state that a
// different init reads would give rows in the order of the columns, wrong
// and in silence.
template <class Init>
concept InitOnlyReads = ::foundation::transfer::Shareable<Init>;

// The arguments of mint_heap_columns: the allocation capability, and one init
// for each column, which gives the element of its column at a position with
// no throw when the mint calls it as a const object.  Each element is a
// HeapColumnElement.  An init holds no linear value by value
// (ArmsHoldNoLinearValue of foundation/core/DoorGates.h): the mint calls it
// for each position and ends it, and a call is no consume.  Each init only
// reads (InitOnlyReads).  The mint lends an init no borrow, so an init has no
// store gate.
template <class Marker, class... Inits>
concept CanMintHeapColumns = AllocationCapability<Marker> && detail::gives_heap_columns_<Inits...>
                          && ArmsHoldNoLinearValue<Inits...> && (InitOnlyReads<Inits> && ...);

// The mint of a HeapColumns.  HeapColumns names it as a friend, and this
// header defines it after HeapColumns.
template <class... Refused, class Marker, class... Inits>
    requires(sizeof...(Refused) == 0) && CanMintHeapColumns<Marker, Inits...>
[[nodiscard]] heap_columns_t<Inits...> mint_heap_columns(Marker allocation, ElementCount count,
                                                         Inits... inits) noexcept;

// The arguments of mint_heap_columns_in_runs: a run of at least one row, the
// arguments of mint_heap_columns, and after_run, which takes the count of the
// built rows, throws nothing and gives nothing.  The mint lends it no borrow of
// a column, so it has no store gate, and it can write what the inits read: no
// init runs during its call.
template <std::size_t RunRows, class Marker, class AfterRun, class... Inits>
concept CanMintHeapColumnsInRuns =
    (RunRows > 0) && CanMintHeapColumns<Marker, Inits...> && ::foundation::linear::HoldsNoLinearValue<AfterRun>
    && ::foundation::linear::LentNothrowCall<AfterRun&, std::size_t>
    && std::is_void_v<::foundation::linear::lent_result_t<AfterRun&, std::size_t>>;

// The mint of a HeapColumns in runs.  HeapColumns names it as a friend, and
// this header defines it after HeapColumns.
template <std::size_t RunRows, class... Refused, class Marker, class AfterRun, class... Inits>
    requires(sizeof...(Refused) == 0) && CanMintHeapColumnsInRuns<RunRows, Marker, AfterRun, Inits...>
[[nodiscard]] heap_columns_t<Inits...> mint_heap_columns_in_runs(Marker allocation, ElementCount count,
                                                                 AfterRun after_run, Inits... inits) noexcept;

// The HeapColumns of the try mint, or the AllocError of its storage.
template <class... Inits>
using HeapColumnsTake = Result<heap_columns_t<Inits...>, ::foundation::alloc::AllocError>;

// The try mint of a HeapColumns.  HeapColumns names it as a friend, and this
// header defines it after HeapColumns.
template <class... Refused, class Marker, class... Inits>
    requires(sizeof...(Refused) == 0) && CanMintHeapColumns<Marker, Inits...>
[[nodiscard]] HeapColumnsTake<Inits...> try_mint_heap_columns(Marker allocation, ElementCount count,
                                                              Inits... inits) noexcept;

// The try mint of a HeapColumns in runs.  HeapColumns names it as a friend, and
// this header defines it after HeapColumns.
template <std::size_t RunRows, class... Refused, class Marker, class AfterRun, class... Inits>
    requires(sizeof...(Refused) == 0) && CanMintHeapColumnsInRuns<RunRows, Marker, AfterRun, Inits...>
[[nodiscard]] HeapColumnsTake<Inits...> try_mint_heap_columns_in_runs(Marker allocation, ElementCount count,
                                                                      AfterRun after_run, Inits... inits) noexcept;

// The door of the columns to the key of the frame doors (the doors of the
// owners above foundation/core/Frame.h).  Its members are private, and
// HeapColumns and FixedColumns are its friends.  The invariants: a column
// owner reads the run of an array of its own only to lend the tail of a
// FixedColumns to a fill body, or to write a row of a HeapColumns at a
// position that one compare proved.  HeapArray and FreshHeapElements name the
// door as a friend.  The door takes the fresh storage of a column from its
// token, and it gives an array only that storage, after mint_heap_columns
// built each element in it.  A home owner row of utils/rule-table.txt keeps
// this definition in this header.
class ColumnsFrameKeyDoor final : ::foundation::NoObject<ColumnsFrameKeyDoor> {
    template <OwnerPlace Place, class... Ts>
        requires HeapColumnSet<Ts...> && std::same_as<detail::block_place_t<Place>, Alloc>
    friend class HeapColumnsOf;
    template <std::size_t N, class... Ts>
        requires FixedColumnSet<N, Ts...>
    friend class FixedColumns;

    // The key of the frame doors, for the runs of the columns of an owner.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }

    // The first element of the fresh storage of a column.  The token gives
    // the storage up, so its end gives nothing back, and the mint builds each
    // element of the column in it.  The door consumes the token, so it takes
    // it as an rvalue.  Complexity: O(1).
    template <class T>
    [[nodiscard]] CRUCIBLE_INLINE static T* take_fresh_(FreshHeapElements<T, alignof(T)>&& fresh) noexcept {
        return std::move(fresh).take_storage();
    }

    // The array of the storage at first, whose count elements the mint built.
    // The storage came from the fresh storage of count elements at the
    // alignment of the element, and count is the HeapCount of that token, so
    // the array holds a count of a layout.  count is above zero, and first is
    // not null.
    template <class T>
    [[nodiscard]] CRUCIBLE_INLINE static HeapArray<T> take_storage_(T* first, HeapCount<T> count) noexcept {
        HeapArray<T> array{};
        array.state_ = typename HeapArray<T>::State{first, count.raw()};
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

    template <OwnerPlace Place, class... Us>
        requires HeapColumnSet<Us...> && std::same_as<detail::block_place_t<Place>, Alloc>
    friend class HeapColumnsOf;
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

namespace detail {

// The class that a pointer to a FixedColumns of the types Ts converts to, for
// each capacity, and a pointer to a HeapColumnsOf of them, for each place, and a
// pointer to no other class.  The two classes are final, so no class derives from one.
template <class... Ts>
struct ColumnsOwnerTest final {
    template <std::size_t N>
    consteval ColumnsOwnerTest(FixedColumns<N, Ts...>*) noexcept {}
    template <class Place>
        requires HeapColumnSet<Ts...>
    consteval ColumnsOwnerTest(HeapColumnsOf<Place, Ts...>*) noexcept {}
};

}  // namespace detail

// A body of the rows of a scope that reaches, through its captures, no writer
// of a HeapColumns or of a FixedColumns of the types of the columns
// (ReachesNoWriterOfEach of foundation/core/TypeWalk.h), and no erased object
// (ReachesNoErasedObject of foundation/core/Frame.h).  A HeapColumns takes new
// storage through a move or an assignment, so a writer of it in the body could
// free the storage that the rows name.  A writer of a FixedColumns could end the
// columns through their owner, such as a Box, while the rows name them.  A
// ColumnsView does not name the capacity or the place of its owner, so the gate
// refuses a writer of a FixedColumns of each capacity and of a HeapColumnsOf of each
// place.  The gate judges by type, as the read frame of a Box does: it also refuses
// a writer of different columns of the same types.
template <class Body, class... Ts>
concept ReachesNoColumnsWriter =
    ReachesNoErasedObject<Body> && ReachesNoWriterOfEach<std::remove_cvref_t<Body>, detail::ColumnsOwnerTest<Ts...>>;

// An argument of with_rows that gives the body no writer of a HeapColumns or of
// a FixedColumns of the types of the columns, and no erased object.  The body
// gets the argument with its value category, so an argument that is not const
// is itself a place that the body can write (HoldsNoWriterOfEach), and a const
// argument gives what it reaches alone (ReachesNoWriterOfEach), as an argument of
// the read frame of a Box does (GivesNoBoxWriter of foundation/core/Ref.h).
template <class Arg, class... Ts>
concept GivesNoColumnsWriter = ReachesNoErasedObject<Arg> && LentArgument<Arg>
                            && ((std::is_const_v<std::remove_reference_t<Arg>>
                                 && ReachesNoWriterOfEach<std::remove_cvref_t<Arg>, detail::ColumnsOwnerTest<Ts...>>)
                                || (!std::is_const_v<std::remove_reference_t<Arg>>
                                    && HoldsNoWriterOfEach<std::remove_cvref_t<Arg>, detail::ColumnsOwnerTest<Ts...>>));

// The call of a body of the rows of a scope: the body takes the rows of the
// brand and then each argument with its value category with no throw, passes
// the gates of a frame body (FrameGates of foundation/core/DoorGates.h), and
// gives a value that does not hold the brand (LeavesScope of
// foundation/core/ScopeMint.h), as the body of mint_branded_scope does.  The
// store gate reads the captures of the body alone, as the read frame of a Box
// with arguments does.  The value borrows no part of an rvalue argument
// (BorrowsNoRvalueArgument of foundation/core/Choice.h).
template <class Body, class Brand, class Rows, class... Args>
concept ReadsRows = ::foundation::brand::IsBrand<Brand> && ::foundation::linear::LentNothrowCall<Body&&, Rows, Args...>
                 && FrameGates<Body> && !std::is_void_v<::foundation::linear::lent_result_t<Body&&, Rows, Args...>>
                 && LeavesScope<::foundation::linear::lent_result_t<Body&&, Rows, Args...>, Brand>
                 && BorrowsNoRvalueArgument<::foundation::linear::lent_result_t<Body&&, Rows, Args...>, Args...>;

// A body of the rows of a scope whose result can borrow a part of an rvalue
// argument: the result twin of each form of with_rows binds to it.
template <class Body, class Rows, class... Args>
concept BorrowsArgumentOfRows =
    FrameGates<Body> && ::foundation::linear::LentNothrowCall<Body&&, Rows, Args...>
    && (!BorrowsNoRvalueArgument<::foundation::linear::lent_result_t<Body&&, Rows, Args...>, Args...>);

namespace detail {

// The result of a scope of rows: the result of the body, as a value.
template <class Body, class Rows, class... Args>
using rows_result_t = std::decay_t<::foundation::linear::lent_result_t<Body&&, Rows, Args...>>;

}  // namespace detail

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
[[nodiscard]]
CRUCIBLE_INLINE constexpr scope_result_t<Fresh, detail::rows_result_t<Body, ColumnRows<Fresh, Ts...>, Args...>>
with_rows(ColumnsView<Ts...> view, Body&& body, Args&&... args) noexcept;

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
concept GivesNoFixedColumnsWriter = ReachesNoErasedObject<Arg> && LentArgument<Arg>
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
[[nodiscard]]
CRUCIBLE_INLINE constexpr scope_result_t<Fresh, detail::rows_result_t<Body, ColumnRows<Fresh, Ts...>, Args...>>
with_rows(FixedColumns<N, Ts...> const& columns, Body&& body, Args&&... args) noexcept;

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
    friend constexpr scope_result_t<Fresh, detail::rows_result_t<Body, ColumnRows<Fresh, Us...>, Args...>>
    with_rows(ColumnsView<Us...> view, Body&& body, Args&&... args) noexcept;
    template <class... Refused, std::size_t M, class... Us, class Body, class... Args,
              ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0 && ReadsRows<Body, Fresh, ColumnRows<Fresh, Us...>, Args...>
                 && ReachesNoFixedColumnsWriter<Body, M, Us...> && (GivesNoFixedColumnsWriter<Args, M, Us...> && ...))
    friend constexpr scope_result_t<Fresh, detail::rows_result_t<Body, ColumnRows<Fresh, Us...>, Args...>>
    with_rows(FixedColumns<M, Us...> const& columns, Body&& body, Args&&... args) noexcept;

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
CRUCIBLE_INLINE constexpr scope_result_t<Fresh, detail::rows_result_t<Body, ColumnRows<Fresh, Ts...>, Args...>>
with_rows(ColumnsView<Ts...> view, Body&& body, Args&&... args) noexcept {
    return detail::call_with_arguments_(static_cast<Body&&>(body), ColumnRows<Fresh, Ts...>{view},
                                        static_cast<Args&&>(args)...);
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <class... Refused, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && LinearBody<Body>
void with_rows(ColumnsView<Ts...> view, Body&& body, Args&&... args) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that can store a borrow outside the scope binds to this overload, so
// the refusal gives its reason (StoringBody of foundation/core/DoorGates.h).
template <class... Refused, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0)
             && StoringBody<Body> && ::foundation::linear::LentCall<Body&&, ColumnRows<Fresh, Ts...>, Args...>
void with_rows(ColumnsView<Ts...> view, Body&& body, Args&&... args) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A body whose result can borrow a part of an rvalue argument binds to this
// overload, so the refusal gives its reason (BorrowsArgumentOfRows).
template <class... Refused, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && BorrowsArgumentOfRows<Body, ColumnRows<Fresh, Ts...>, Args...>
void with_rows(ColumnsView<Ts...> view, Body&& body, Args&&... args) = delete(CRUCIBLE_RVALUE_ARGUMENT_RESULT_REFUSAL);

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
    delete("a body or an argument of the rows of a scope reaches a writer of a HeapColumns or of a FixedColumns of the "
           "types of the columns, or an erased object, so code in the body could free or write the storage that the "
           "rows name: give the body the columns as const, and write them before or after the scope.  An argument "
           "also keeps no borrow of a local of the body: " CRUCIBLE_LENT_ARGUMENT_CURE);

// The columns of one count on the heap: one HeapArray for each column.  The
// mint gives each column the same count, and no door changes a count, so the
// count of the first column is the count of each.  A HeapColumns owns its
// columns alone, so it moves between threads as its elements do
// (foundation/Transfer.h).
template <OwnerPlace Place, class... Ts>
    requires HeapColumnSet<Ts...> && std::same_as<detail::block_place_t<Place>, Alloc>
class [[nodiscard]][[= ::foundation::transfer::by_arguments{}]] HeapColumnsOf final {
    // The moves of this class carry the arrays, so each array is handed on.
    using Columns = Record<HeapArray<Ts, HandedOn>...>;
    Columns columns_{};

    // The columns of a member take the arrays of the columns of a function.
    template <OwnerPlace Other, class... Us>
        requires HeapColumnSet<Us...> && std::same_as<detail::block_place_t<Other>, Alloc>
    friend class HeapColumnsOf;

    template <class... Refused, class Marker, class... Inits>
        requires(sizeof...(Refused) == 0) && CanMintHeapColumns<Marker, Inits...>
    friend heap_columns_t<Inits...> mint_heap_columns(Marker allocation, ElementCount count, Inits... inits) noexcept;
    template <std::size_t RunRows, class... Refused, class Marker, class AfterRun, class... Inits>
        requires(sizeof...(Refused) == 0) && CanMintHeapColumnsInRuns<RunRows, Marker, AfterRun, Inits...>
    friend heap_columns_t<Inits...> mint_heap_columns_in_runs(Marker allocation, ElementCount count, AfterRun after_run,
                                                              Inits... inits) noexcept;
    template <class... Refused, class Marker, class... Inits>
        requires(sizeof...(Refused) == 0) && CanMintHeapColumns<Marker, Inits...>
    friend HeapColumnsTake<Inits...> try_mint_heap_columns(Marker allocation, ElementCount count,
                                                           Inits... inits) noexcept;
    template <std::size_t RunRows, class... Refused, class Marker, class AfterRun, class... Inits>
        requires(sizeof...(Refused) == 0) && CanMintHeapColumnsInRuns<RunRows, Marker, AfterRun, Inits...>
    friend HeapColumnsTake<Inits...> try_mint_heap_columns_in_runs(Marker allocation, ElementCount count,
                                                                   AfterRun after_run, Inits... inits) noexcept;

    constexpr explicit HeapColumnsOf(Columns&& columns) noexcept : columns_{static_cast<Columns&&>(columns)} {}

    // The fresh storage of the column of T, at the alignment of T.
    template <class T>
    using FreshColumn = FreshHeapElements<T, alignof(T)>;

    // The fresh storage of each column, or the AllocError of the first column
    // that the allocation door refuses.
    using FreshTake = Result<Record<FreshColumn<Ts>...>, ::foundation::alloc::AllocError>;

    // The first element of one column, which starts in the fresh storage from
    // the call of init at the position 0.  It gives the address of the column.
    // The token holds at least one element.
    template <class T, class Init>
    [[nodiscard]] CRUCIBLE_INLINE static T* start_column_(FreshColumn<T>&& fresh, Init const& init) noexcept {
        T* const storage = ColumnsFrameKeyDoor::take_fresh_<T>(std::move(fresh));
        return ::new(static_cast<void*>(storage)) T(::foundation::linear::call_lent(init, std::size_t{0}));
    }

    // The elements of one column from position up to end: each starts in its
    // place from one call of init at its position, in the order of the
    // positions.  The call of init gives the element itself, so the element is
    // built one time, with no copy and no move, and no object of it exists
    // outside the column.  Complexity: O(end - position) calls of init.
    template <class T, class Init>
    CRUCIBLE_INLINE static void extend_column_(T* first, std::size_t position, std::size_t end,
                                               Init const& init) noexcept {
        for (; position != end; ++position) {
            static_cast<void>(::new(static_cast<void*>(first + position))
                                  T(::foundation::linear::call_lent(init, position)));
        }
    }

    // The array of one column of count elements.  The array takes the storage
    // after the last element, so no array names a column with a part of its
    // elements.  count is above zero, and it is the count of the token.  The
    // allocation door bounds the count, so each position stays in the storage.
    // The array takes the HeapCount of the token.  Complexity: O(count) calls
    // of init.
    template <class T, class Init>
    [[nodiscard]] CRUCIBLE_INLINE static HeapArray<T> build_column_(FreshColumn<T>&& fresh, std::size_t count,
                                                                    Init const& init) noexcept {
        HeapCount<T> const counted = fresh.count();
        T* const first = start_column_<T>(std::move(fresh), init);
        extend_column_<T>(first, 1, count, init);
        return ColumnsFrameKeyDoor::take_storage_<T>(first, counted);
    }

    // The columns of count rows, built RunRows rows at a time from their first
    // elements.  Each run stands in each column before the call of after_run
    // with the count of the built rows.  The arrays take the storage after the
    // last run.  count is above zero, and counted holds it for each column.
    // Complexity: O(count) calls of each init, and one call of after_run for
    // each run.
    template <std::size_t RunRows, class AfterRun, class... Inits>
    [[nodiscard]] static HeapColumnsOf fill_runs_(std::size_t count, AfterRun& after_run, HeapCount<Ts>... counted,
                                                  Ts*... first, Inits const&... inits) noexcept {
        std::size_t begin = 1;
        std::size_t end = min(RunRows, count);
        while (true) {
            (extend_column_<Ts>(first, begin, end, inits), ...);
            ::foundation::linear::call_lent(after_run, end);
            if (end == count) break;
            begin = end;
            end += min(RunRows, count - end);
        }
        return HeapColumnsOf{Columns{ColumnsFrameKeyDoor::take_storage_<Ts>(first, counted)...}};
    }

    // The columns of count rows in the fresh storage of each column.  The
    // list builds the columns one after the other, in the order of the
    // columns: each call of the first init, then each call of the second
    // init, and so on.  count is above zero.  The list consumes the tokens:
    // each token goes to the builder of its column as an rvalue.  Complexity:
    // O(count) calls of each init.
    template <std::size_t... Is, class... Inits>
    [[nodiscard]] static HeapColumnsOf fill_columns_(Record<FreshColumn<Ts>...>&& fresh, std::size_t count,
                                                     std::index_sequence<Is...> /*positions*/,
                                                     Inits const&... inits) noexcept {
        return HeapColumnsOf{Columns{build_column_<Ts>(std::move(fresh.at(index<Is>())), count, inits)...}};
    }

    // count rows of the plain mint.  Each column takes its storage from the
    // allocation door that does not fail, in the order of the columns, before
    // the first call of an init.  One count serves the columns of each
    // element type, so the count of each column enters through expect_fits
    // of its own element: one compare for each column, and a count past the
    // layout of a column ends the process before its allocation.
    // The token of the mint goes to the take of each column.
    // Complexity: one allocation for each column, and O(count) calls of each
    // init.
    template <class... Inits>
    [[nodiscard]] static HeapColumnsOf build_(Alloc const& alloc, std::size_t count, Inits const&... inits) noexcept {
        if (count == 0) {
            return HeapColumnsOf{};
        }
        return fill_columns_(expect_fresh_columns_(alloc, count), count, std::index_sequence_for<Ts...>{}, inits...);
    }

    // The fresh storage of count elements of each column, from the door that
    // does not fail, in the order of the columns.
    [[nodiscard]] static Record<FreshColumn<Ts>...> expect_fresh_columns_(Alloc const& alloc,
                                                                          std::size_t count) noexcept {
        return Record<FreshColumn<Ts>...>{detail::fresh_heap_elements_<Ts, alignof(Ts), Alloc>(
            alloc, HeapCount<Ts>::expect_fits(count, "the rows of the columns fit a layout of each column"))...};
    }

    // count rows of the mint in runs, with the storage of each column as in the
    // plain mint.  The list starts the first element of each column, in the
    // order of the columns.  Complexity: one allocation for each column, and
    // the cost of the runs.
    template <std::size_t RunRows, class AfterRun, std::size_t... Is, class... Inits>
    [[nodiscard]] static HeapColumnsOf build_in_runs_(Alloc const& alloc, std::size_t count, AfterRun& after_run,
                                                      std::index_sequence<Is...> /*positions*/,
                                                      Inits const&... inits) noexcept {
        if (count == 0) {
            return HeapColumnsOf{};
        }
        return start_runs_<RunRows>(expect_fresh_columns_(alloc, count), count, after_run, std::index_sequence<Is...>{},
                                    inits...);
    }

    // count rows in runs, in the fresh storage of each column.  count is above
    // zero.  Complexity: the cost of the runs.
    template <std::size_t RunRows, class AfterRun, std::size_t... Is, class... Inits>
    [[nodiscard]] static HeapColumnsOf start_runs_(Record<FreshColumn<Ts>...>&& fresh, std::size_t count,
                                                   AfterRun& after_run, std::index_sequence<Is...> /*positions*/,
                                                   Inits const&... inits) noexcept {
        Record<HeapCount<Ts>...> const counted{fresh.at(index<Is>()).count()...};
        return fill_runs_<RunRows>(count, after_run, counted.at(index<Is>())...,
                                   start_column_<Ts>(std::move(fresh.at(index<Is>())), inits)..., inits...);
    }

    // The fresh storage of count elements of each column, taken in the order
    // of the columns, or the AllocError of the first column that the door
    // that can fail refuses.  taken holds the storage of the columns before
    // the next one.  A refusal returns at once, and the tokens of taken end
    // with the calls before it, so each gives its storage back and no later
    // column takes storage.  Complexity: one allocation for each column, and
    // one call for each column.
    template <class... Taken>
    [[nodiscard]] static FreshTake take_fresh_columns_(Alloc const& alloc, ElementCount count,
                                                       Taken&&... taken) noexcept {
        constexpr std::size_t next = sizeof...(Taken);
        if constexpr (next == sizeof...(Ts)) {
            return FreshTake{Record<FreshColumn<Ts>...>{static_cast<Taken&&>(taken)...}};
        } else {
            using Next = column_element_t<next, Ts...>;
            auto column = detail::try_fresh_heap_elements_<Next, alignof(Next), Alloc>(alloc, count);
            if (column.is_err()) [[unlikely]] {
                return FreshTake{err(column.err().value_or(::foundation::alloc::AllocError::out_of_memory))};
            }
            return take_fresh_columns_(alloc, count, static_cast<Taken&&>(taken)...,
                                       std::move(column).expect("a take with no error holds storage"));
        }
    }

    // count rows of the try mint, or the AllocError of the first column that
    // the allocation door refuses.  A refusal comes before the first call of
    // an init, so no element starts and no owner holds a part of the columns.
    // A Result of a HeapColumns names a complete HeapColumns, so the return
    // type is deduced in the body.  Complexity: one allocation for each
    // column, and O(count) calls of each init.
    template <class... Inits>
    [[nodiscard]] static auto try_build_(Alloc const& alloc, ElementCount count, Inits const&... inits) noexcept {
        return try_fill_(alloc, count, [&](Record<FreshColumn<Ts>...>&& fresh) noexcept {
            return fill_columns_(std::move(fresh), count.raw(), std::index_sequence_for<Ts...>{}, inits...);
        });
    }

    // The same for the try mint in runs.  A refusal comes before the first call of
    // after_run too.
    template <std::size_t RunRows, class AfterRun, class... Inits>
    [[nodiscard]] static auto try_build_in_runs_(Alloc const& alloc, ElementCount count, AfterRun& after_run,
                                                 Inits const&... inits) noexcept {
        return try_fill_(alloc, count, [&](Record<FreshColumn<Ts>...>&& fresh) noexcept {
            return start_runs_<RunRows>(std::move(fresh), count.raw(), after_run, std::index_sequence_for<Ts...>{},
                                        inits...);
        });
    }

    // What fill builds in the fresh storage of each column, the columns of no row
    // for a count of zero, or the AllocError of the first refused column.
    template <class Fill>
    [[nodiscard]] static auto try_fill_(Alloc const& alloc, ElementCount count, Fill const& fill) noexcept {
        using Built = Result<HeapColumnsOf, ::foundation::alloc::AllocError>;
        if (count.raw() == 0) {
            return Built{HeapColumnsOf{}};
        }
        FreshTake taken = take_fresh_columns_(alloc, count);
        if (taken.is_err()) [[unlikely]] {
            return Built{err(taken.err().value_or(::foundation::alloc::AllocError::out_of_memory))};
        }
        return Built{
            ::foundation::linear::call_lent(fill, std::move(taken).expect("a take with no error holds the storage"))};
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

    // True when the end of an element of a column can run code of a caller (the code of
    // an element of foundation/core/Owner.h).
    [[nodiscard]] static consteval bool ends_with_code_() noexcept { return (EndRunsCode<Ts> || ...); }

    // Puts the columns of from in the place of the own ones.  The code of an old element
    // can end the owner of from, and it can read this owner.  So each column of from
    // moves out first, and the old columns end after each new one stands in its place.
    constexpr void replace_columns_(Columns& from) noexcept {
        Columns taken{static_cast<Columns&&>(from)};
        Columns const held{static_cast<Columns&&>(columns_)};
        columns_ = static_cast<Columns&&>(taken);
    }

public:
    // The columns of no row: no storage.
    constexpr HeapColumnsOf() noexcept = default;

    // A move takes the storage of each column and leaves the source with no
    // row.  The assignment that the language writes goes column by column, and the
    // end of an old column can run the code of an element.  So columns with such
    // code take the replacement as a whole (replace_columns_).
    constexpr HeapColumnsOf(HeapColumnsOf&&) noexcept
        requires(!StayingPlace<Place>)
    = default;
    constexpr HeapColumnsOf& operator=(HeapColumnsOf&&) noexcept
        requires(!StayingPlace<Place> && !ends_with_code_())
    = default;
    constexpr HeapColumnsOf& operator=(HeapColumnsOf&& from) noexcept
        requires(!StayingPlace<Place> && ends_with_code_())
    {
        replace_columns_(from.columns_);
        return *this;
    }
    HeapColumnsOf(HeapColumnsOf const&) =
        delete("a HeapColumns owns its columns alone: a copy would free them two times");
    HeapColumnsOf&
    operator=(HeapColumnsOf const&) = delete("a HeapColumns owns its columns alone: a copy would free them two times");
    ~HeapColumnsOf() = default;

    // The most bytes of the heap of so many rows, with no block of an element: one block for each
    // column.
    [[nodiscard]] static constexpr ByteCount most_block_bytes(ElementCount rows) noexcept {
        std::size_t total = 0;
        ((total =
              strict_add(total, ::foundation::alloc::block_bytes(ByteCount{strict_mul(rows.raw(), sizeof(Ts))}).raw())),
         ...);
        return ByteCount{total};
    }

    // The doors of the columns of a member, as CRUCIBLE_OWNER_OF_A_MEMBER of
    // foundation/core/Storage.h gives them to an owner on the core.
    [[nodiscard]] constexpr HeapColumnsOf(
        HeapColumnsOf&& from, WholeMove const& = whole_move_at(std::meta::access_context::current())) noexcept
        requires StayingPlace<Place>
        : columns_{static_cast<Columns&&>(from.columns_)} {}
    template <std::same_as<HandedOn> End>
        requires StayingPlace<Place>
    [[nodiscard]] constexpr HeapColumnsOf(HeapColumnsOf<End, Ts...>&& from) noexcept
        : columns_{static_cast<Columns&&>(from.columns_)} {}
    template <StayingPlace End>
        requires(!std::same_as<End, Place>)
    HeapColumnsOf(HeapColumnsOf<End, Ts...>&&) =
        delete("the columns of a member with the word WithHolder or UntilReplaced end with their holder, so their "
               "storage goes to no other owner: move the whole holder, or give the member the word HandedOn");
    template <OwnerPlace End>
        requires detail::ReplacesBlock<HeapColumnsOf, Place, End>
    constexpr HeapColumnsOf& operator=(HeapColumnsOf<End, Ts...>&& from) noexcept {
        replace_columns_(from.columns_);
        return *this;
    }
    template <OwnerPlace End>
        requires StayingPlace<Place> && (!detail::ReplacesBlock<HeapColumnsOf, Place, End>)
    HeapColumnsOf& operator=(HeapColumnsOf<End, Ts...>&&) = delete(CRUCIBLE_BLOCK_REPLACED_REFUSAL);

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

// count rows, with one init for each column: the element of a column at each
// position starts in its place from one call of the init of the column at
// that position.  The allocation capability comes first, so each allocation
// shows at its call.  The type of a column is the type that its init gives.
// The mint builds the columns one after the other, so it calls the first
// init for each position in order, then the second init, and so on.
// Complexity: one allocation for each column, and O(count) calls of each
// init.
template <class... Refused, class Marker, class... Inits>
    requires(sizeof...(Refused) == 0) && CanMintHeapColumns<Marker, Inits...>
heap_columns_t<Inits...> mint_heap_columns(Marker allocation, ElementCount count, Inits... inits) noexcept {
    return heap_columns_t<Inits...>::build_(allocation, count.raw(), inits...);
}

// count rows, built RunRows rows at a time, with a call of after_run(end) after
// each run: the rows before end stand in each column, and no later call of an
// init has a position before end.  So after_run can end what the inits read
// there.  Complexity: one allocation for each column, O(count) calls of each
// init, and one call of after_run for each run.
template <std::size_t RunRows, class... Refused, class Marker, class AfterRun, class... Inits>
    requires(sizeof...(Refused) == 0) && CanMintHeapColumnsInRuns<RunRows, Marker, AfterRun, Inits...>
heap_columns_t<Inits...> mint_heap_columns_in_runs(Marker allocation, ElementCount count, AfterRun after_run,
                                                   Inits... inits) noexcept {
    return heap_columns_t<Inits...>::template build_in_runs_<RunRows>(allocation, count.raw(), after_run,
                                                                      std::index_sequence_for<Inits...>{}, inits...);
}

// An init that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <class... Refused, class Marker, class... Inits>
    requires(sizeof...(Refused) == 0) && AllocationCapability<Marker> && (LinearBody<Inits> || ...)
void mint_heap_columns(Marker allocation, ElementCount count, Inits... inits) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// The reason of the twin of an init that the mint cannot call as a const
// object, such as a closure that is mutable.
#define CRUCIBLE_MUTABLE_COLUMN_INIT_REFUSAL                                                                           \
    "the mint of a HeapColumns calls each init as a const object, and this init has no const call: a mutable closure " \
    "keeps state from call to call, and the mint builds the columns one after the other, so the state would follow "   \
    "the order of the columns and not of the rows.  Compute the element from the position alone, or mint constant "    \
    "columns and write each row with set_row in one pass"

// The reason of the twin of an init that reaches a place that it could
// write (InitOnlyReads).
#define CRUCIBLE_WRITING_COLUMN_INIT_REFUSAL                                                                           \
    "an init of the mint of a HeapColumns reaches a place that it could write, such as a counter that it captures by " \
    "a reference that is not const, or a pointer.  The mint builds the columns one after the other, so state that "    \
    "one init writes and a different init reads would follow the order of the columns and not of the rows.  Capture "  \
    "each object by value or by a reference to const, or mint constant columns and write each row with set_row in "    \
    "one pass"

// An init with a call that is not const binds to this overload.
template <class... Refused, class Marker, class... Inits>
    requires(sizeof...(Refused) == 0)
             && AllocationCapability<Marker> && (::foundation::linear::LentCall<Inits&, std::size_t> && ...)
             && ArmsHoldNoLinearValue<Inits...> && (!(::foundation::linear::LentCall<Inits const&, std::size_t> && ...))
void mint_heap_columns(Marker allocation, ElementCount count,
                       Inits... inits) = delete(CRUCIBLE_MUTABLE_COLUMN_INIT_REFUSAL);

// An init that reaches a place that it could write binds to this overload.
template <class... Refused, class Marker, class... Inits>
    requires(sizeof...(Refused) == 0)
             && AllocationCapability<Marker> && (::foundation::linear::LentCall<Inits const&, std::size_t> && ...)
             && ArmsHoldNoLinearValue<Inits...> && (!(InitOnlyReads<Inits> && ...))
void mint_heap_columns(Marker allocation, ElementCount count,
                       Inits... inits) = delete(CRUCIBLE_WRITING_COLUMN_INIT_REFUSAL);

// The try form of mint_heap_columns, for a count from data outside the
// program: count rows, with one init for each column, or the AllocError of
// the first column whose storage the allocation door refuses (the fallible
// doors of foundation/alloc/Layout.h).  The columns before it give their
// storage back, and no init runs.  A count of zero gives the columns of no
// row.  A count whose bytes in a column pass kMaxBlockBytes gives
// layout_too_large, and a refused request gives out_of_memory.  The inits
// run in the order of the plain mint.  Complexity: one allocation for each
// column, and O(count) calls of each init.
template <class... Refused, class Marker, class... Inits>
    requires(sizeof...(Refused) == 0) && CanMintHeapColumns<Marker, Inits...>
HeapColumnsTake<Inits...> try_mint_heap_columns(Marker allocation, ElementCount count, Inits... inits) noexcept {
    return heap_columns_t<Inits...>::try_build_(allocation, count, inits...);
}

// The try form of mint_heap_columns_in_runs, as try_mint_heap_columns is the try form
// of mint_heap_columns.  A refusal comes before the first call of an init and of
// after_run, so the rows that after_run would end still stand.  Complexity: one
// allocation for each column, O(count) calls of each init, and one call of after_run for
// each run.
template <std::size_t RunRows, class... Refused, class Marker, class AfterRun, class... Inits>
    requires(sizeof...(Refused) == 0) && CanMintHeapColumnsInRuns<RunRows, Marker, AfterRun, Inits...>
HeapColumnsTake<Inits...> try_mint_heap_columns_in_runs(Marker allocation, ElementCount count, AfterRun after_run,
                                                        Inits... inits) noexcept {
    return heap_columns_t<Inits...>::template try_build_in_runs_<RunRows>(allocation, count, after_run, inits...);
}

// The twins of the try mint, as the twins of the plain mint: an init that
// holds a linear value by value, an init with a call that is not const, and
// an init that reaches a place that it could write.
template <class... Refused, class Marker, class... Inits>
    requires(sizeof...(Refused) == 0) && AllocationCapability<Marker> && (LinearBody<Inits> || ...)
void try_mint_heap_columns(Marker allocation, ElementCount count,
                           Inits... inits) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <class... Refused, class Marker, class... Inits>
    requires(sizeof...(Refused) == 0)
             && AllocationCapability<Marker> && (::foundation::linear::LentCall<Inits&, std::size_t> && ...)
             && ArmsHoldNoLinearValue<Inits...> && (!(::foundation::linear::LentCall<Inits const&, std::size_t> && ...))
void try_mint_heap_columns(Marker allocation, ElementCount count,
                           Inits... inits) = delete(CRUCIBLE_MUTABLE_COLUMN_INIT_REFUSAL);
template <class... Refused, class Marker, class... Inits>
    requires(sizeof...(Refused) == 0)
             && AllocationCapability<Marker> && (::foundation::linear::LentCall<Inits const&, std::size_t> && ...)
             && ArmsHoldNoLinearValue<Inits...> && (!(InitOnlyReads<Inits> && ...))
void try_mint_heap_columns(Marker allocation, ElementCount count,
                           Inits... inits) = delete(CRUCIBLE_WRITING_COLUMN_INIT_REFUSAL);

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
    // of the fill.  The test reads the result only of a body that the lent
    // call test admits, so a linear body gives false and binds to its twin.
    template <class Body, class Fresh>
    static constexpr bool is_fill_body_ = [] consteval {
        if constexpr (::foundation::linear::LentNothrowCall<Body&&, ViewMut<Ts, Fresh>...>) {
            return std::is_same_v<::foundation::linear::lent_result_t<Body&&, ViewMut<Ts, Fresh>...>,
                                  ViewMut<First, Fresh>>;
        } else {
            return false;
        }
    }();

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
        return ::foundation::linear::call_lent(static_cast<Body&&>(body),
                                               ViewMut<Ts, Fresh>{key, tail_run_<Is>(key, count)}...);
    }

    // Moves each part into the element of its column at a free row.
    template <std::size_t... Is>
    CRUCIBLE_INLINE constexpr void put_row_(Index<N> at, std::index_sequence<Is...> /*positions*/,
                                            Ts&&... parts) noexcept {
        (columns_.at(index<Is>()).set(at, static_cast<Ts&&>(parts)), ...);
    }

    template <std::size_t... Is>
    [[nodiscard]] constexpr ColumnsView<Ts...> view_(std::index_sequence<Is...> /*positions*/) const noexcept {
        std::size_t const count = size();
        return ColumnsView<Ts...>{Record<View<Ts const>...>{columns_.at(index<Is>()).view().prefix_up_to(count)...}};
    }

public:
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

    // Puts the parts of a row after the last filled row, and gives the index
    // of the row, or Full when the columns hold N rows.  The door takes the
    // parts one by one and not a Record of the row, as set_row of a
    // HeapColumns does: each part is then stored one time, with no Record in
    // memory.  The Full names the Record of the parts as the type of the row
    // that got no place, and it holds no value.  One compare.  Complexity:
    // O(1).
    [[nodiscard]] constexpr Result<Index<N>, Full<Record<Ts...>>> append(Ts... parts) & noexcept {
        if (count_ == N) [[unlikely]] {
            return err(Full<Record<Ts...>>{});
        }
        // The compare above bounds the count, so the check of the index
        // costs no instruction.
        Index<N> const at = Index<N>::check(count_).expect("a count below N is an index below N");
        put_row_(at, std::index_sequence_for<Ts...>{}, static_cast<Ts&&>(parts)...);
        count_ = static_cast<Word>(count_ + Word{1});
        return at;
    }
    void append(Ts... parts) && = delete("an append into temporary columns puts a row into an object that the full "
                                         "expression ends");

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
        requires(sizeof...(Refused) == 0) && (LentElement<Ts> && ...) && is_fill_body_<Body, Fresh> && FrameGates<Body>
             && ReachesNoLoanKey<Body, key_brand> && ReachesNoErasedObject<Body>
    scope_result_t<Fresh, std::size_t> fill_tail(Body&& body) & noexcept {
        ::foundation::linear::lend_kept(body);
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
        requires(sizeof...(Refused) == 0) && (StoringElementOf<Body, Ts> || ...)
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
CRUCIBLE_INLINE constexpr scope_result_t<Fresh, detail::rows_result_t<Body, ColumnRows<Fresh, Ts...>, Args...>>
with_rows(FixedColumns<N, Ts...> const& columns, Body&& body, Args&&... args) noexcept {
    return detail::call_with_arguments_(static_cast<Body&&>(body), ColumnRows<Fresh, Ts...>{columns.view()},
                                        static_cast<Args&&>(args)...);
}

// The rows of temporary columns would end with the full expression.
template <class... Refused, std::size_t N, class... Ts, class Body, class... Args>
void with_rows(FixedColumns<N, Ts...> const&& columns, Body&& body, Args&&... args) =
    delete("the rows of temporary columns end with the full expression: name the columns first");

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <class... Refused, std::size_t N, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && LinearBody<Body>
void with_rows(FixedColumns<N, Ts...> const& columns, Body&& body,
               Args&&... args) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that can store a borrow outside the scope binds to this overload, so
// the refusal gives its reason (StoringBody of foundation/core/DoorGates.h).
template <class... Refused, std::size_t N, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0)
             && StoringBody<Body> && ::foundation::linear::LentCall<Body&&, ColumnRows<Fresh, Ts...>, Args...>
void with_rows(FixedColumns<N, Ts...> const& columns, Body&& body,
               Args&&... args) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A body whose result can borrow a part of an rvalue argument binds to this
// overload, so the refusal gives its reason (BorrowsArgumentOfRows).
template <class... Refused, std::size_t N, class... Ts, class Body, class... Args,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && BorrowsArgumentOfRows<Body, ColumnRows<Fresh, Ts...>, Args...>
void with_rows(FixedColumns<N, Ts...> const& columns, Body&& body,
               Args&&... args) = delete(CRUCIBLE_RVALUE_ARGUMENT_RESULT_REFUSAL);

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
           "const, and write them before or after the scope.  An argument also keeps no borrow of a local of the "
           "body: " CRUCIBLE_LENT_ARGUMENT_CURE);

}  // namespace foundation::core
