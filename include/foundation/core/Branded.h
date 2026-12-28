#pragma once

// The branded scope of the Region family: proven indexes for a View whose
// count no type holds.
//
//   mint_branded_scope(view, body)
//                       calls body with the BrandedView of view, which has the
//                       fresh brand of the instance of the mint, and gives the
//                       result of body
//   BrandedView<T, Brand>
//                       the View of one scope.  Its count never changes, so an
//                       index that it proves stays below its count
//   BrandedIndex<Brand> an index of one word below the count of the BrandedView
//                       of Brand.  Only that view makes one: index(raw) gives
//                       an Option, and indices() and enumerate() give each one
//
// Operations of a branded view
//   size(), view(), for (x : view)
//   index(raw)          Option<BrandedIndex<Brand>>: one compare
//   indices()           each BrandedIndex<Brand>, in order
//   at(index)           the element at a BrandedIndex<Brand>, with no check
//   enumerate()         each element with its BrandedIndex: a Record of the
//                       index and a Ref with the brand BrandedElement<Brand>
//   take_next(cursor)   the index or the pair at a cursor of indices() or of
//                       enumerate() that a holder keeps, or no value at the
//                       end, and a step of the cursor: one end test.  The Ref
//                       of the pair reads a const element
//   parallel(other)     Option<BrandedView<U, Brand>>: the View other with the
//                       brand of the scope when its count is the same, one
//                       compare.  Each index of the scope then reads each
//                       parallel array with no check
//
// Writes
//   mint_branded_scope(std::move(run), body)
//                       the scope over a ViewMut, the unique borrow of a run
//                       that a frame door gives (foundation/core/Frame.h).
//                       body gets the BrandedViewMut of the run by reference
//   writer.set(index, value)
//                       the element at a BrandedIndex<Brand> becomes value,
//                       with no check.  The element has a trivial destructor
//   writer.size(), writer.indices()
//                       as for a BrandedView
//   writer.view()       the BrandedView of the const elements.  parallel() of
//                       it gives each read run of the same count the brand, so
//                       one index reads those runs and writes this one
//
// The brand of a scope proves a position and not a life.  The view can be a
// run of any owner, and parallel() takes a run of an owner that can end before
// the scope.  So a Ref of an element has the brand BrandedElement<Brand>, which
// names the scope in its argument.  No gate takes such a Ref for a loan that the
// scope or an owner of its brand gave.
//
// The result of the body must not hold the brand: a BrandedIndex or a Ref of
// the scope outside it would prove nothing about a later scope.  The mint
// refuses a result type that names the brand at each depth of its template
// arguments, and the body must give a value, because the mint is
// [[nodiscard]].  An index holds a std::size_t, so it proves each count of a
// View, and the mint takes each View with no check.
//
// A brand belongs to an instance of the mint, not to one call.  A loop or a
// pointer to the mint calls one instance again, so a static local of the
// body could keep an index for a later scope of fewer elements, and at() has
// no check.  The brand is a scope brand (CRUCIBLE_SCOPE_BRAND of
// foundation/Brand.h), so the rule brand-escape of the quarantine plugin
// makes each object of static or thread storage duration that holds it a
// compile error (neg_branded_scope_static_local).  The gate of the mint and
// its return type (scope_result_t of foundation/core/ScopeMint.h) refuse each
// result that holds it, also in a capture or a field
// (neg_branded_scope_returns_closure).
//
// with_rows of foundation/core/Columns.h opens the same scope over the
// columns of one count: one BrandedView of each column, with one brand, so
// one index reads each column with no check.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/ScopeMint.h>

#include <compare>
#include <concepts>
#include <cstddef>
#include <meta>
#include <type_traits>

namespace foundation::core {

template <::foundation::brand::IsBrand Brand>
class BrandedIndex;

template <class T, ::foundation::brand::IsBrand Brand>
class BrandedView;

template <class T, ::foundation::brand::IsBrand Brand>
class BrandedViewMut;

namespace detail {

template <::foundation::brand::IsBrand Brand>
class BrandedIndexRange;
template <class Element, ::foundation::brand::IsBrand Brand>
class BrandedEnumerateRange;
template <class Element, ::foundation::brand::IsBrand Brand>
class BrandedEnumerateCursor;

}  // namespace detail

// The rows of one scope over the columns of one count
// (foundation/core/Columns.h).
template <::foundation::brand::IsBrand Brand, class... Ts>
class ColumnRows;

// The brand of a Ref of an element of a branded view of the brand Scope.  The
// element belongs to the owner of the run, and no type of the view names that
// owner.
template <::foundation::brand::IsBrand Scope>
struct BrandedElement final {};

// The door of the cursor of an enumerate loop over a branded view to the door
// of a Ref (the doors of the owners above foundation/core/Ref.h).  Its one
// member is private, and BrandedEnumerateCursor is its one friend.  The
// invariant: the cursor reads only a position below the count of its branded
// view, so each element that it reads is live, and the brand of the Ref is the
// brand of the elements of that view.  A home owner row of utils/rule-table.txt
// keeps this definition in this header.
class BrandedRefDoor final : ::foundation::NoObject<BrandedRefDoor> {
    template <class Element, ::foundation::brand::IsBrand Brand>
    friend class detail::BrandedEnumerateCursor;

    // The element at the position of the cursor of a view of the brand Scope.
    template <::foundation::brand::IsBrand Scope, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, BrandedElement<Scope>> lend_(T& object) noexcept {
        return detail::RefDoor::lend<BrandedElement<Scope>>(object);
    }
};

// An index below the count of the BrandedView of Brand.  The largest
// std::size_t is no index, because the count of a View is at most
// max_view_count, so an Option<BrandedIndex<Brand>> has the size of the
// index.  The mark equal_bytes: the == compares the word, the one part with
// bytes.  The byte_seal member has no ==, so the == cannot be defaulted.
template <::foundation::brand::IsBrand Brand>
class[[= equal_bytes{}]] BrandedIndex final {
    std::size_t value_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <class T, ::foundation::brand::IsBrand OtherBrand>
    friend class BrandedView;
    friend class detail::BrandedIndexRange<Brand>;
    template <class Element, ::foundation::brand::IsBrand OtherBrand>
    friend class detail::BrandedEnumerateCursor;

    constexpr explicit BrandedIndex(std::size_t value) noexcept : value_{value} {}

public:
    // The number, which is below the count of the view of Brand.
    [[nodiscard]] constexpr std::size_t raw() const noexcept { return value_; }

    // The niche of an Option of a BrandedIndex (the niche protocol of
    // foundation/core/Choice.h): the largest std::size_t, which no index
    // holds.
    [[nodiscard]] static constexpr BrandedIndex niche_empty(niche_key<BrandedIndex> const& /*key*/) noexcept {
        return BrandedIndex{max_of<std::size_t>};
    }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<BrandedIndex> const& /*key*/) const noexcept {
        return value_ == max_of<std::size_t>;
    }

    [[nodiscard]] friend constexpr bool operator==(BrandedIndex left, BrandedIndex right) noexcept {
        return left.value_ == right.value_;
    }
    [[nodiscard]] friend constexpr std::strong_ordering operator<=>(BrandedIndex left, BrandedIndex right) noexcept {
        return left.value_ <=> right.value_;
    }
};

namespace detail {

// The position of a loop over the indexes of a branded view: the next index
// and the count, in the places of foundation/core/Cursor.h.  A read or a step
// at the end ends the process in each build.  The position starts at or
// before the count, and a step at the count ends the process, so the position
// never passes the count.  Thus each check is the compare of the position
// with the end, the same compare as the test of the loop, and the optimizer
// removes the two checks in a loop that compares the cursor with the End of
// its range first.  The test is the order at_or_after.  It proves the position
// below the count, so the optimizer also removes the fact that at() of a view
// states, and a loop over the columns of a table is the loop of raw pointers.
// The test equal leaves that fact in the loop as a branch.
template <::foundation::brand::IsBrand Brand>
class BrandedIndexCursor {
    using Places = CursorPlaces<BrandedIndexCursor, std::size_t, CursorEndTest::at_or_after>;

public:
    // The End of a loop over the indexes: it gives no read and no step.
    using End = typename Places::End;

private:
    Places places_{0, 0};

    friend class BrandedIndexRange<Brand>;

    static constexpr char read_at_end_[] = "a read through the end cursor of a loop over the indexes of a branded view";
    static constexpr char step_at_end_[] = "a step past the end cursor of a loop over the indexes of a branded view";

    constexpr BrandedIndexCursor(std::size_t at, std::size_t end) noexcept : places_{at, end} {}

public:
    // The cursor at the end of a loop.
    constexpr BrandedIndexCursor(End end) noexcept : places_{end} {}

    [[nodiscard]] CRUCIBLE_INLINE constexpr BrandedIndex<Brand> operator*() const noexcept {
        return BrandedIndexRange<Brand>::index_at_(places_.template at_for_read<read_at_end_>());
    }

    CRUCIBLE_INLINE constexpr BrandedIndexCursor& operator++() noexcept {
        places_.template step<step_at_end_>();
        return *this;
    }

    // The index at the cursor, and a step of the cursor past it, or no value
    // at the end.  A holder that keeps a cursor between two calls in the body
    // of the scope reads each index with it.  The read and the step test the
    // end again, and the optimizer folds the two tests into the first one,
    // because the three read the same places with no write between them.
    // The door is a hidden friend, which argument-dependent lookup finds:
    // write take_next(cursor) with no qualifier.  Complexity: O(1).
    [[nodiscard]] friend constexpr Option<BrandedIndex<Brand>> take_next(BrandedIndexCursor& cursor) noexcept {
        if (cursor.places_.is_at_end()) {
            return none;
        }
        BrandedIndex<Brand> const index = *cursor;
        ++cursor;
        return Option<BrandedIndex<Brand>>::some(index);
    }

    // A const cursor and a temporary cursor bind to this overload, so the
    // refusal gives its reason.
    friend void take_next(BrandedIndexCursor const& cursor) = delete(
        "take_next steps the cursor, so a const cursor or a temporary one keeps no step: give the cursor that "
        "the holder keeps");

    [[nodiscard]] friend constexpr bool operator==(BrandedIndexCursor const& left,
                                                   BrandedIndexCursor const& right) noexcept {
        return left.places_ == right.places_;
    }

    // True when the cursor is at the end of its loop.  The compare reads no
    // part of the End.
    [[nodiscard]] CRUCIBLE_INLINE friend constexpr bool operator==(BrandedIndexCursor const& cursor,
                                                                   End const& /*end*/) noexcept {
        return cursor.places_.is_at_end();
    }
};

// Each index of a branded view, in order.
template <::foundation::brand::IsBrand Brand>
class BrandedIndexRange {
    std::size_t count_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <class T, ::foundation::brand::IsBrand OtherBrand>
    friend class ::foundation::core::BrandedView;
    friend class BrandedIndexCursor<Brand>;

    constexpr explicit BrandedIndexRange(std::size_t count) noexcept : count_{count} {}

    // The index at a position below the count of the view.
    [[nodiscard]] static constexpr BrandedIndex<Brand> index_at_(std::size_t position) noexcept {
        return BrandedIndex<Brand>{position};
    }

public:
    [[nodiscard]] constexpr BrandedIndexCursor<Brand> begin() const noexcept {
        return BrandedIndexCursor<Brand>{0, count_};
    }
    [[nodiscard]] constexpr typename BrandedIndexCursor<Brand>::End end() const noexcept {
        return BrandedIndexCursor<Brand>::Places::end_at(count_);
    }
};

// The position of a loop over the elements of a branded view with their
// indexes.  The position is a full word, so it is also the offset of the
// element, and the index of each step comes from it after its compare.  As
// for BrandedIndexCursor, the position never passes the count, so each check
// is the compare of the position with the end by order.  A cursor at the End of
// a loop holds no first element, and it reads none.
template <class Element, ::foundation::brand::IsBrand Brand>
class BrandedEnumerateCursor {
    using Places = CursorPlaces<BrandedEnumerateCursor, std::size_t, CursorEndTest::at_or_after>;

public:
    // The End of an enumerate loop: it gives no read and no step.
    using End = typename Places::End;

private:
    Element* first_ = nullptr;
    Places places_{0, 0};

    friend class BrandedEnumerateRange<Element, Brand>;

    static constexpr char read_at_end_[] = "a read through the end cursor of an enumerate loop over a branded view";
    static constexpr char step_at_end_[] = "a step past the end cursor of an enumerate loop over a branded view";

    constexpr BrandedEnumerateCursor(Element* first, std::size_t at, std::size_t end) noexcept
        : first_{first}, places_{at, end} {}

public:
    // The cursor at the end of a loop.
    constexpr BrandedEnumerateCursor(End end) noexcept : places_{end} {}

    [[nodiscard]] CRUCIBLE_INLINE constexpr Record<BrandedIndex<Brand>, Ref<Element, BrandedElement<Brand>>>
    operator*() const noexcept {
        std::size_t const at = places_.template at_for_read<read_at_end_>();
        return {BrandedIndex<Brand>{at}, BrandedRefDoor::lend_<Brand>(first_[at])};
    }

    CRUCIBLE_INLINE constexpr BrandedEnumerateCursor& operator++() noexcept {
        places_.template step<step_at_end_>();
        return *this;
    }

    // The element at the cursor with its index, and a step of the cursor past
    // it, or no value at the end, as take_next of the cursor of indices().
    // The Ref has the brand of the elements of the view, and it reads: a Ref
    // copies, so a Ref that writes would be a second writer of the element.  A
    // holder that writes reads *cursor and steps the cursor with ++cursor.
    // Complexity: O(1).
    [[nodiscard]] friend constexpr Option<Record<BrandedIndex<Brand>, Ref<Element const, BrandedElement<Brand>>>>
    take_next(BrandedEnumerateCursor& cursor) noexcept {
        using Pair = Record<BrandedIndex<Brand>, Ref<Element const, BrandedElement<Brand>>>;
        if (cursor.places_.is_at_end()) {
            return none;
        }
        auto const [index, element] = *cursor;
        ++cursor;
        return Option<Pair>::some(Pair{index, element});
    }

    // A const cursor and a temporary cursor bind to this overload, so the
    // refusal gives its reason.
    friend void take_next(BrandedEnumerateCursor const& cursor) = delete(
        "take_next steps the cursor, so a const cursor or a temporary one keeps no step: give the cursor that "
        "the holder keeps");

    [[nodiscard]] friend constexpr bool operator==(BrandedEnumerateCursor const& left,
                                                   BrandedEnumerateCursor const& right) noexcept {
        return left.places_ == right.places_;
    }

    // True when the cursor is at the end of its loop.  The compare reads no
    // part of the End.
    [[nodiscard]] CRUCIBLE_INLINE friend constexpr bool operator==(BrandedEnumerateCursor const& cursor,
                                                                   End const& /*end*/) noexcept {
        return cursor.places_.is_at_end();
    }
};

// The elements of a branded view, each with its index.
template <class Element, ::foundation::brand::IsBrand Brand>
class BrandedEnumerateRange {
    Element* first_ = nullptr;
    std::size_t count_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    template <class T, ::foundation::brand::IsBrand OtherBrand>
    friend class ::foundation::core::BrandedView;

    constexpr BrandedEnumerateRange(Element* first, std::size_t count) noexcept : first_{first}, count_{count} {}

public:
    [[nodiscard]] constexpr BrandedEnumerateCursor<Element, Brand> begin() const noexcept {
        return BrandedEnumerateCursor<Element, Brand>{first_, 0, count_};
    }
    [[nodiscard]] constexpr typename BrandedEnumerateCursor<Element, Brand>::End end() const noexcept {
        return BrandedEnumerateCursor<Element, Brand>::Places::end_at(count_);
    }
};

}  // namespace detail

// The public names of the two ranges that a branded view gives: indices()
// and enumerate().  A caller can name the type of a range and call its
// begin() and end().  The constructors stay private.
template <::foundation::brand::IsBrand Brand>
using BrandedIndexRange = detail::BrandedIndexRange<Brand>;
template <class Element, ::foundation::brand::IsBrand Brand>
using BrandedEnumerateRange = detail::BrandedEnumerateRange<Element, Brand>;

// The arguments of mint_branded_scope: a body that takes the BrandedView of
// the scope with no throw, passes the gates of a frame body (FrameGates of
// foundation/core/DoorGates.h), and gives a value that does not hold the
// brand (LeavesScope of foundation/core/ScopeMint.h).  The gates: the body
// holds no linear value by value, because the mint calls the body and a call is
// no consume, and it stores no borrow outside the scope.
template <class T, class Body, class Brand>
concept CanMintBrandedScope = ::foundation::brand::IsBrand<Brand> && (std::is_const_v<T> || LentElement<T>)
                           && ::foundation::linear::LentNothrowCall<Body&&, BrandedView<T, Brand>> && FrameGates<Body>
                           && !std::is_void_v<::foundation::linear::lent_result_t<Body&&, BrandedView<T, Brand>>>
                           && LeavesScope<::foundation::linear::lent_result_t<Body&&, BrandedView<T, Brand>>, Brand>;

namespace detail {

// The result of mint_branded_scope: the result of the body, as a value.
template <class Body, class T, class Brand>
using branded_scope_result_t = std::decay_t<::foundation::linear::lent_result_t<Body&&, BrandedView<T, Brand>>>;

}  // namespace detail

// The mint of a branded scope.  BrandedView names it as a friend, and this
// header defines it after BrandedView.
template <class... Refused, class T, std::size_t Extent, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0 && CanMintBrandedScope<T, Body, Fresh>)
[[nodiscard]] constexpr scope_result_t<Fresh, detail::branded_scope_result_t<Body, T, Fresh>>
mint_branded_scope(View<T, Extent> view, Body&& body) noexcept;

// The View of one branded scope.  It comes only from mint_branded_scope,
// and its count never changes, so each BrandedIndex<Brand> stays below it.
// It holds the View that the mint took.  The four friends that build a
// BrandedView are the mint, with the fresh brand of its instance, parallel()
// of a BrandedView of the same brand, from a View of the same count, the rows
// of a scope over columns (ColumnRows of foundation/core/Columns.h), from the
// Views of columns of one count with the fresh brand of the scope, and the
// writer of a scope (BrandedViewMut below), from its own run.
template <class T, ::foundation::brand::IsBrand Brand>
class BrandedView final {
    View<T> run_{};

    template <class... Refused, class U, std::size_t Extent, class Body, ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0 && CanMintBrandedScope<U, Body, Fresh>)
    friend constexpr scope_result_t<Fresh, detail::branded_scope_result_t<Body, U, Fresh>>
    mint_branded_scope(View<U, Extent> view, Body&& body) noexcept;
    template <class U, ::foundation::brand::IsBrand OtherBrand>
    friend class BrandedView;
    template <::foundation::brand::IsBrand OtherBrand, class... Columns>
    friend class ColumnRows;
    template <class U, ::foundation::brand::IsBrand OtherBrand>
    friend class BrandedViewMut;

    constexpr explicit BrandedView(View<T> run) noexcept : run_{run} {}

public:
    // The count of the elements, which never changes.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return run_.size(); }

    // The plain View of the elements.  It has no brand, so an index of the
    // scope proves nothing about it.
    [[nodiscard]] constexpr View<T> view() const noexcept { return run_; }

    [[nodiscard]] constexpr ViewCursor<T> begin() const noexcept { return view().begin(); }
    [[nodiscard]] constexpr typename ViewCursor<T>::End end() const noexcept { return view().end(); }

    // The index raw of this view, or no value when raw is not below its
    // count.  One compare.
    [[nodiscard]] constexpr Option<BrandedIndex<Brand>> index(std::size_t raw) const noexcept {
        if (raw >= size()) {
            return Option<BrandedIndex<Brand>>{none};
        }
        return Option<BrandedIndex<Brand>>::some(BrandedIndex<Brand>{raw});
    }

    // Each index of this view, in order: the loop
    // `for (BrandedIndex<Brand> index : view.indices())`.
    [[nodiscard]] constexpr BrandedIndexRange<Brand> indices() const noexcept {
        return BrandedIndexRange<Brand>{size()};
    }

    // The element at an index of this view.  The brand proves the index below
    // the count, so the read has no check.  The assume reads a local copy of
    // the count.  An assume that reads the member of the count makes GCC 16
    // keep the view in memory, and a loop then stores the view again for each
    // read.
    [[nodiscard]] constexpr T& at(BrandedIndex<Brand> index) const noexcept {
        std::size_t const position = index.raw();
        std::size_t const count = size();
        [[assume(position < count)]];
        return first_of_(detail::BaseLayerRead{}, run_)[position];
    }

    // The loop `for (auto [index, element] : view.enumerate())`: each element
    // with its index, and a Ref with the brand BrandedElement<Brand>.
    [[nodiscard]] constexpr BrandedEnumerateRange<T, Brand> enumerate() const noexcept {
        return BrandedEnumerateRange<T, Brand>{first_of_(detail::BaseLayerRead{}, run_), size()};
    }

    // The BrandedView of other with the brand of this scope, or no value when
    // other has a different count: one compare.  The two counts are equal and
    // never change, so each index of the scope is below the count of the
    // result too, and at() of the result has no check.  The parallel arrays
    // of one run, such as the columns of a table, then share one index.
    template <class U, std::size_t Extent>
    [[nodiscard]] constexpr Option<BrandedView<U, Brand>> parallel(View<U, Extent> other) const noexcept {
        if (other.size() != size()) {
            return Option<BrandedView<U, Brand>>{none};
        }
        return Option<BrandedView<U, Brand>>::some(BrandedView<U, Brand>{View<U>{other}});
    }
};

// Calls body with the BrandedView of view, with the fresh brand of the
// instance of the mint, and gives the result of body.  An index holds each
// count of a View, so the mint has no check.  The pack refuses each explicit
// argument, so no caller names the brand.
template <class... Refused, class T, std::size_t Extent, class Body, ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0 && CanMintBrandedScope<T, Body, Fresh>)
constexpr scope_result_t<Fresh, detail::branded_scope_result_t<Body, T, Fresh>>
mint_branded_scope(View<T, Extent> view, Body&& body) noexcept {
    return ::foundation::linear::call_lent(static_cast<Body&&>(body), BrandedView<T, Fresh>{View<T>{view}});
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).  The
// overload tests no call, as the twin of call_lent does.
template <class... Refused, class T, std::size_t Extent, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && LinearBody<Body>
void mint_branded_scope(View<T, Extent> view, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that can store a borrow outside the scope binds to this overload, so
// the refusal gives its reason (StoringBody of foundation/core/DoorGates.h).
// The store test comes before the call, so the twin reads no call of an
// admitted body with its own brand.
template <class... Refused, class T, std::size_t Extent, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0)
             && StoringBody<Body> && ::foundation::linear::LentCall<Body&&, BrandedView<T, Fresh>>
void mint_branded_scope(View<T, Extent> view, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// The arguments of mint_branded_scope over a ViewMut: a body that takes the
// BrandedViewMut of the scope by reference, under the rules of
// CanMintBrandedScope.  The body gives set() a value that it can build from its
// own locals, so the mint takes no element that can keep a borrow of a local
// (LentElement of foundation/core/CaptureStore.h).
template <class T, class Body, class Brand>
concept CanMintBrandedWrites =
    ::foundation::brand::IsBrand<Brand> && (std::is_const_v<T> || LentElement<T>)
    && ::foundation::linear::LentNothrowCall<Body&&, BrandedViewMut<T, Brand>&> && FrameGates<Body>
    && !std::is_void_v<::foundation::linear::lent_result_t<Body&&, BrandedViewMut<T, Brand>&>>
    && LeavesScope<::foundation::linear::lent_result_t<Body&&, BrandedViewMut<T, Brand>&>, Brand>;

namespace detail {

// The result of mint_branded_scope over a ViewMut: the result of the body, as
// a value.
template <class Body, class T, class Brand>
using branded_writes_result_t = std::decay_t<::foundation::linear::lent_result_t<Body&&, BrandedViewMut<T, Brand>&>>;

}  // namespace detail

template <class... Refused, class T, ::foundation::brand::IsBrand Frame, std::size_t Extent, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0 && CanMintBrandedWrites<T, Body, Fresh>)
[[nodiscard]] constexpr scope_result_t<Fresh, detail::branded_writes_result_t<Body, T, Fresh>>
mint_branded_scope(ViewMut<T, Frame, Extent>&& run, Body&& body) noexcept;

// The writer of the run of one branded scope.  It comes only from
// mint_branded_scope, which takes the unique borrow of the run.  So it is the
// one writer of the run while the scope lasts, and it does not copy.  It does
// not move, because a writer that gave its run up would hold no element for an
// index of the scope.  A body takes it by reference.
template <class T, ::foundation::brand::IsBrand Brand>
class BrandedViewMut final {
    BrandedView<T, Brand> run_;

    template <class... Refused, class U, ::foundation::brand::IsBrand Frame, std::size_t Extent, class Body,
              ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0 && CanMintBrandedWrites<U, Body, Fresh>)
    friend constexpr scope_result_t<Fresh, detail::branded_writes_result_t<Body, U, Fresh>>
    mint_branded_scope(ViewMut<U, Frame, Extent>&& run, Body&& body) noexcept;

    constexpr explicit BrandedViewMut(View<T> run) noexcept : run_{run} {}

public:
    BrandedViewMut(BrandedViewMut const&) = delete("a BrandedViewMut is the one writer of its run: a body takes it by "
                                                   "reference");
    BrandedViewMut& operator=(BrandedViewMut const&) = delete("a BrandedViewMut is the one writer of its run: a body "
                                                              "takes it by reference");
    ~BrandedViewMut() = default;

    // The count of the elements, which never changes.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return run_.size(); }

    // Each index of the run, in order.
    [[nodiscard]] constexpr BrandedIndexRange<Brand> indices() const noexcept { return run_.indices(); }

    // The element at an index of the scope becomes value, with no check (at of a
    // BrandedView).  The door ends the old value, so the element is one that a
    // holder can drop, as for set of a FixedArray.  It gives no reference to an
    // element, so no code writes the run past the writer.
    //
    // view() lends the elements beside the writer, so a body can hold a View of
    // the storage of the old element across the call.  An owner frees its
    // storage in its destructor.  So the element has a trivial destructor, and
    // its end frees nothing that such a View names.
    constexpr void set(BrandedIndex<Brand> index, T value) & noexcept
        requires std::is_nothrow_move_assignable_v<T> && DroppablePayload<T> && std::is_trivially_destructible_v<T>
    {
        run_.at(index) = static_cast<T&&>(value);
    }
    void set(BrandedIndex<Brand> index, T value) &
        requires(!std::is_trivially_destructible_v<T>)
    = delete("the scope lends its elements beside the writer, so its set takes no element whose end can free storage: "
             "write such an element through set or exchange of the owner of the run, outside its frame");

    // The run for a read, with the brand of the scope.  Its index() proves a
    // number, and its parallel() gives a read run of the same count the brand.
    [[nodiscard]] constexpr BrandedView<T const, Brand> view() const& noexcept {
        return BrandedView<T const, Brand>{run_.view()};
    }
};

// Calls body with the writer of run, with the fresh brand of the instance of
// the mint, and gives the result of body.  The door takes the ViewMut, so the
// caller keeps no writer of the run.  The owner of the run stays in the frame
// that gave the ViewMut (foundation/core/Frame.h).
template <class... Refused, class T, ::foundation::brand::IsBrand Frame, std::size_t Extent, class Body,
          ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0 && CanMintBrandedWrites<T, Body, Fresh>)
constexpr scope_result_t<Fresh, detail::branded_writes_result_t<Body, T, Fresh>>
mint_branded_scope(ViewMut<T, Frame, Extent>&& run, Body&& body) noexcept {
    BrandedViewMut<T, Fresh> writer{View<T>{detail::take_run_(run)}};
    return ::foundation::linear::call_lent(static_cast<Body&&>(body), writer);
}

// The refused twins of the door over a ViewMut, as for a View.  The store twin
// also takes an element that can keep a borrow (StoringElementOf of
// foundation/core/DoorGates.h).
template <class... Refused, class T, ::foundation::brand::IsBrand Frame, std::size_t Extent, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && LinearBody<Body>
void mint_branded_scope(ViewMut<T, Frame, Extent>&& run, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <class... Refused, class T, ::foundation::brand::IsBrand Frame, std::size_t Extent, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0)
             && StoringElementOf<Body, T> && ::foundation::linear::LentCall<Body&&, BrandedViewMut<T, Fresh>&>
void mint_branded_scope(ViewMut<T, Frame, Extent>&& run, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

}  // namespace foundation::core
