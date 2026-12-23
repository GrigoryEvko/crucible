#pragma once

// A cursor that goes around a run of at least one element, such as the ops of
// a region that a replay follows again and again.  It is never at the end of
// its run: a step from the last element goes back to the first, and tells
// that it did.  So a read needs no test.  Its door takes the View of the run.
// A View of a fixed extent holds at least one element by its type
// (ViewExtent of foundation/core/Region.h refuses the extent zero), so that
// door has no check.  A View of a dynamic extent gives an Option, with no
// value for a run with no element: one compare, and no end of the process.
// The header stands apart from Cursor.h, so only its users read it.

#include <foundation/ByteSeal.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>

#include <concepts>
#include <cstddef>

namespace foundation::core {

// The result of one step of a cyclic cursor: the cursor moved to the next
// element, or it went from the last element back to the first.
enum class CycleStep : unsigned char {
    inside = 0,
    wrapped = 1,
};

template <class Element>
class CyclicCursor {
    Element* first_ = nullptr;
    Element* at_ = nullptr;
    Element* end_ = nullptr;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    // The cursor reads the element of first and the count that follows it,
    // so each door proves a count of one or more first.
    constexpr CyclicCursor(Element* first, std::size_t count) noexcept
        : first_{first}, at_{first}, end_{first + count} {}

public:
    // The cyclic cursor at the first element of run.  The fixed extent
    // proves an element, so the door has no check.  A holder calls this one
    // time for each run, such as for the run of a constant.
    template <class Source, std::size_t Extent>
        requires(Extent != dynamic_extent) && std::convertible_to<View<Source, Extent>, View<Element, Extent>>
    [[nodiscard]] static constexpr CyclicCursor cycle_from(View<Source, Extent> run) noexcept {
        return CyclicCursor{first_of_(detail::BaseLayerRead{}, View<Element, Extent>{run}), Extent};
    }

    // The cyclic cursor at the first element of run, or no value when run
    // holds no element.  One compare.  The result is an
    // Option<CyclicCursor>.  The return type is deduced, so the Option is
    // named only where this class is complete.
    template <class Source>
        requires std::convertible_to<View<Source>, View<Element>>
    [[nodiscard]] static constexpr auto cycle_from(View<Source> run) noexcept {
        using Result = Option<CyclicCursor>;
        View<Element> const elements{run};
        if (elements.is_empty()) return Result{none};
        return Result::some(CyclicCursor{first_of_(detail::BaseLayerRead{}, elements), elements.size()});
    }

    // The element at the cursor.  The cursor is never at the end, so the
    // read has no test.
    [[nodiscard]] constexpr Element& operator*() const noexcept { return *at_; }

    // A step to the next element, or from the last element back to the
    // first.  The one compare is the test of the wrap.
    CRUCIBLE_INLINE constexpr CycleStep step() noexcept {
        ++at_;
        if (at_ == end_) [[unlikely]] {
            at_ = first_;
            return CycleStep::wrapped;
        }
        return CycleStep::inside;
    }

    // The cursor at the first element again.
    constexpr void rewind() noexcept { at_ = first_; }

    // The count of the elements before the cursor in its run.
    [[nodiscard]] constexpr std::size_t position() const noexcept { return static_cast<std::size_t>(at_ - first_); }

    // The count of the elements of the run, at least one.
    [[nodiscard]] constexpr std::size_t count() const noexcept { return static_cast<std::size_t>(end_ - first_); }
};

}  // namespace foundation::core
