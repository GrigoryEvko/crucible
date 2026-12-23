#pragma once

// The position of a loop over a run of elements: the cursor of a View of
// foundation/core/Region.h and of a TextView of foundation/core/Text.h.
//
// A cursor knows the end of its run.  A read or a step at the end ends the
// process in each build, so a cursor never leaves its run.  A loop compares
// the cursor with the end before each read and each step, and the optimizer
// removes the two checks there, so the count of the run is the only bound of
// the loop.  A holder that keeps a cursor between two calls, such as the
// replay of a region, asks the cursor itself: is_at_end() and remaining()
// read its end, and they need no end cursor of the run.  Such a holder reads
// each element with take_next(cursor) of the header of the owner of the
// cursor, which gives the element or no value and steps the cursor with one
// end test.  Argument-dependent lookup finds the door of each cursor, so a
// holder writes take_next(cursor) with no qualifier.
//
// The constructor of a cursor takes the key detail::ViewCursorKey.  Only the
// two doors of the owners of a run build the key, and each door is private to
// its owners: View and ViewMut give out cursors through
// detail::ViewCursorDoor, and TextView through detail::TextCursorDoor.  So no
// other code of the base builds a cursor over a run that it names.  The key
// is no template, so no explicit specialization of a template reaches it.
// The seal refuses std::bit_cast and a lifetime start over bytes.
//
// Places of a cursor
//   Each cursor of a loop over a run of the base holds its position and the
//   end of its loop in one member of the class detail::CursorPlaces.  The
//   places hold the end test and the two checks: a read and a step at the end
//   end the process in each build.  The end of a loop is no cursor: it is the
//   End of the places, and the compare of a cursor with it is the end test of
//   the cursor.  So a loop tests the end one time for each step, and a read
//   of the End of a range does not compile.  The cursor class gives only its
//   read, its step and the texts of its two exits.  The places are a member
//   of the cursor and no base class, so the walk of a borrow reads the
//   position as a part of the cursor, and no cursor names a friend of a
//   different header.
//
// Place of the doors of a cursor
//   The read, the step and the end test of each cursor carry CRUCIBLE_INLINE
//   (foundation/Platform.h).  A loop folds its three end tests into one only
//   when they stand in the loop.  A step out of line would be a call for each
//   element, and it would keep the cursor in memory.

#include <foundation/ByteSeal.h>
#include <foundation/Platform.h>
#include <foundation/core/Fatal.h>

#include <cstddef>

namespace foundation::core {

namespace detail {

// The end test of the places of a cursor.
enum class CursorEndTest : unsigned char {
    // The position is equal to the end.  A cursor steps onto its end, so one
    // compare of two positions is the test.
    equal,
    // The position is at or after the end.  The order tells the optimizer
    // that each position that the cursor reads lies below the end.
    at_or_after,
    // The end is the count of the type of the cursor, so the places hold the
    // position alone, and the test is the position at or after that count.
    at_count,
};

// The end place of a cursor: the position of the end, or nothing for the
// test at_count, whose end is a constant of the type.
struct NoEndPlace final {};

template <class Position, CursorEndTest Test>
struct CursorEndPlace final {
    using type = Position;
};

template <class Position>
struct CursorEndPlace<Position, CursorEndTest::at_count> final {
    using type = NoEndPlace;
};

// The places of a cursor of the class Cursor: its position and the end of its
// loop, the end test, and the two checks of a read and a step.  Cursor is a
// tag that keeps the End of each cursor class apart, and the places read no
// member of it.  Count is the end of the test at_count, and zero for each
// other test.  A text of an exit is a template argument, so the call of fatal
// takes a constant.  Complexity: each operation is one compare at most.
template <class Cursor, class Position, CursorEndTest Test = CursorEndTest::equal, std::size_t Count = 0>
    requires((Test == CursorEndTest::at_count) == (Count > 0))
class CursorPlaces final {
    Position at_{};
    [[no_unique_address]] typename CursorEndPlace<Position, Test>::type end_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    // The end of a loop of the cursor: the type of end() of its range.  It
    // holds the position of the end and gives no read and no step, and the
    // compare of a cursor with an End reads no part of it.  The one door that
    // gives an End a position is end_at() of these places, a detail name.
    // Each other End comes from the implicit default constructor, at the
    // empty position: null for a pointer, 0 for a count.  A cursor from such
    // an End is at its own end.  For the test at_count it is at the position
    // 0, the first index of an IndexRange, which any code can make.  So a
    // forged End reads no memory, and the class declares no constructor.
    class End final {
        Position at_{};
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

        friend CursorPlaces;
    };

    // The places of a cursor at at of a loop that ends at end.
    constexpr CursorPlaces(Position at, Position end) noexcept
        requires(Test != CursorEndTest::at_count)
        : at_{at}, end_{end} {}

    // The places of a cursor at at of a loop that ends at Count.
    constexpr explicit CursorPlaces(Position at) noexcept
        requires(Test == CursorEndTest::at_count)
        : at_{at} {}

    // The places of a cursor at the End of a loop.
    constexpr explicit CursorPlaces(End end) noexcept : at_{end.at_} {
        if constexpr (Test != CursorEndTest::at_count) end_ = end.at_;
    }

    // The End of a loop that ends at the position end.
    [[nodiscard]] static constexpr End end_at(Position end) noexcept {
        End result{};
        result.at_ = end;
        return result;
    }

    // True when the cursor is at the end of its loop, where no element is.
    // The test of each kind is one expression, and the two checks below
    // write it again in place of a call: a constant evaluation counts each
    // call, and a loop of a table at compile time pays it for each step.
    [[nodiscard]] CRUCIBLE_INLINE constexpr bool is_at_end() const noexcept {
        if constexpr (Test == CursorEndTest::at_count) {
            return at_ >= Count;
        } else if constexpr (Test == CursorEndTest::equal) {
            return at_ == end_;
        } else {
            return at_ >= end_;
        }
    }

    // The position of the cursor, for a read.  A read at the end ends the
    // process with the text Text.
    template <auto const& Text>
    [[nodiscard]] CRUCIBLE_INLINE constexpr Position at_for_read() const noexcept {
        if constexpr (Test == CursorEndTest::at_count) {
            if (at_ >= Count) [[unlikely]] {
                ::foundation::core::fatal(Text);
            }
        } else if constexpr (Test == CursorEndTest::equal) {
            if (at_ == end_) [[unlikely]] {
                ::foundation::core::fatal(Text);
            }
        } else {
            if (at_ >= end_) [[unlikely]] {
                ::foundation::core::fatal(Text);
            }
        }
        return at_;
    }

    // A step of the cursor by Delta positions: 1 forward, -1 back, or a run of
    // Delta elements.  A step at the end ends the process with the text Text.
    // The door changes the position in place and gives no reference to it,
    // so no caller writes the position past the check.
    template <auto const& Text, std::ptrdiff_t Delta = 1>
        requires(Delta != 0)
    CRUCIBLE_INLINE constexpr void step() noexcept {
        if constexpr (Test == CursorEndTest::at_count) {
            if (at_ >= Count) [[unlikely]] {
                ::foundation::core::fatal(Text);
            }
        } else if constexpr (Test == CursorEndTest::equal) {
            if (at_ == end_) [[unlikely]] {
                ::foundation::core::fatal(Text);
            }
        } else {
            if (at_ >= end_) [[unlikely]] {
                ::foundation::core::fatal(Text);
            }
        }
        if constexpr (Delta == 1) {
            ++at_;
        } else if constexpr (Delta == -1) {
            --at_;
        } else {
            at_ += Delta;
        }
    }

    // The position and the end of the loop, for a count of the elements left.
    [[nodiscard]] constexpr Position at() const noexcept { return at_; }
    [[nodiscard]] constexpr Position end() const noexcept
        requires(Test != CursorEndTest::at_count)
    {
        return end_;
    }

    // Two cursors of one loop are equal when they are at the same position.
    [[nodiscard]] friend constexpr bool operator==(CursorPlaces const& left, CursorPlaces const& right) noexcept {
        return left.at_ == right.at_;
    }
};

// The doors of the key of a cursor.  This header declares them, and the key
// names them as its friends.  The header of each owner of a run defines its
// door, and the owners of that header are the friends of the door:
// ViewCursorDoor of foundation/core/Region.h for View and ViewMut, and
// TextCursorDoor of foundation/core/Text.h for TextView.  A home owner row of
// utils/rule-table.txt keeps the one definition of each door in its header.
// So a unit that includes this header and not the header of a door cannot
// define a door of its own.
class ViewCursorDoor;
class TextCursorDoor;

class [[nodiscard]] ViewCursorKey final {
    friend class ViewCursorDoor;
    friend class TextCursorDoor;

    constexpr ViewCursorKey() noexcept {}
    constexpr ViewCursorKey(ViewCursorKey const&) noexcept {}

public:
    ViewCursorKey& operator=(ViewCursorKey const&) = delete("a key of a cursor lives for one construction");
};

}  // namespace detail

template <class Element>
class ViewCursor;

namespace detail {

// The End of the loop of a run that ends at end.  The key keeps this door to
// the owners of a run, as for the constructor of a cursor.
template <class Element>
[[nodiscard]] constexpr typename ViewCursor<Element>::End end_of_view_run_(ViewCursorKey const& key,
                                                                           Element* end) noexcept;

}  // namespace detail

template <class Element>
class ViewCursor {
    using Places = detail::CursorPlaces<ViewCursor, Element*>;

public:
    // The End of a loop over a run: it gives no read and no step.
    using End = typename Places::End;

private:
    Places places_{nullptr, nullptr};

    template <class Other>
    friend constexpr typename ViewCursor<Other>::End detail::end_of_view_run_(detail::ViewCursorKey const& key,
                                                                              Other* end) noexcept;

    static constexpr char read_at_end_[] = "a read through the end cursor of a View";
    static constexpr char step_at_end_[] = "a step past the end cursor of a View";

public:
    // The cursor at at of a run that ends at end.  The caller is an owner of
    // the run in the base layer, which proves that at and end bound one run.
    constexpr ViewCursor(detail::ViewCursorKey const&, Element* at, Element* end) noexcept : places_{at, end} {}

    // The cursor at the end of a loop.
    constexpr ViewCursor(End end) noexcept : places_{end} {}

    [[nodiscard]] CRUCIBLE_INLINE constexpr Element& operator*() const noexcept {
        return *places_.template at_for_read<read_at_end_>();
    }

    CRUCIBLE_INLINE constexpr ViewCursor& operator++() noexcept {
        places_.template step<step_at_end_>();
        return *this;
    }

    // True when the cursor is at the end of its run, where no element is.
    // The test reads the end of the cursor, so a holder of a cursor needs no
    // End of the run.
    [[nodiscard]] CRUCIBLE_INLINE constexpr bool is_at_end() const noexcept { return places_.is_at_end(); }

    // The count of the elements from the cursor to the end of its run.  A
    // cursor never leaves its run, so the count is never negative.  The count
    // of the run minus this count is the position of the cursor in the run.
    [[nodiscard]] constexpr std::size_t remaining() const noexcept {
        return static_cast<std::size_t>(places_.end() - places_.at());
    }

    [[nodiscard]] friend constexpr bool operator==(ViewCursor const& left, ViewCursor const& right) noexcept {
        return left.places_ == right.places_;
    }

    // True when the cursor is at the end of its loop.  The compare reads no
    // part of the End.
    [[nodiscard]] CRUCIBLE_INLINE friend constexpr bool operator==(ViewCursor const& cursor,
                                                                   End const& /*end*/) noexcept {
        return cursor.places_.is_at_end();
    }
};

namespace detail {

template <class Element>
constexpr typename ViewCursor<Element>::End end_of_view_run_(ViewCursorKey const& /*key*/, Element* end) noexcept {
    return ViewCursor<Element>::Places::end_at(end);
}

}  // namespace detail

}  // namespace foundation::core
