#pragma once

// A value that only code with the GIL opens, and the entries that CPython calls with it.
//
//   GilCell<T>             a T of the process, which the GIL guards
//   cell.with(gil, body)   lends the T to body, for the holder of the proof of the GIL
//   GilSlots<Value, N>     N slots of values, whose one door exchanges the value of a slot
//   gil_entry<&function>   the function that CPython calls for function, which takes the
//                          proof as its first argument
//
// The value
//   The door takes the proof, and the value is private.  So a function with no proof cannot
//   reach it, and the signature of each function on the way to it names the proof.
//
// One frame at a time
//   A cell has static storage, so each function can name it, also one that a body calls.
//   The value keeps one flag for that: a door inside of a frame of the same cell ends the
//   process.  Else the inner frame could end an element that the outer one reads.
//
//   So a body calls nothing that can run code of a program.  The end of an object of Python
//   and the end of a tensor can do that.  A body takes such an object out of the value, and
//   its caller ends it after the frame.  The flag costs a load, a test and two stores.
//
// The body
//   A body throws nothing, and it gives a value and no reference.  The cells hold lists and
//   objects of PyTorch and of CPython, and no walk of the base can judge their addresses.  So
//   the door does not ask whether a body keeps the address of a part, as ProofCell of
//   fixy/handle/ProofCell.h does.
//
// The entries
//   CPython holds the GIL when it calls a method of a module, a slot of a type and a watcher.
//   So the function for it makes the proof and asks nothing.  A program puts gil_entry only
//   into a table of CPython, or calls it from an entry that CPython finds by its name.

#include "gil_proof.h"

#include <fixy/Core.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace crucible::vessel {

// A body of the door of a cell of T (the body of the header comment).
template <class Body, class T>
concept GilCellBody = ::foundation::linear::LentNothrowCall<Body&&, T&>
                   && !std::is_reference_v<::foundation::linear::lent_result_t<Body&&, T&>>;

template <class T>
    requires std::is_nothrow_default_constructible_v<T>
class GilCell final : ::foundation::Pinned<GilCell<T>> {
public:
    // A value-initialized T, in no frame.
    constexpr GilCell() noexcept = default;

    // Runs body on the value, and gives its result.  A call inside of another frame of this
    // cell ends the process.  Complexity: the cost of body.
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[gil-cell-values]: a cell holds lists of PyTorch and objects of CPython, and a body takes them out")
    template <class Body>
        requires GilCellBody<Body, T>
    constexpr auto with(GilHeld const& /*gil*/, Body&& body) noexcept {
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        Frame const frame{is_open_};
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), value_);
    }

private:
    [[noreturn]] CRUCIBLE_COLD static void report_second_frame_() noexcept {
        ::fixy::fatal("GilCell: a body opened the value of its own cell again, and the first frame still reads it.  "
                      "Take out what the call needs, and make the call after the frame.");
    }

    // The life of one frame: the value is open from its start to its end.
    class Frame final {
    public:
        constexpr explicit Frame(bool& is_open) noexcept : is_open_{is_open} {
            if (is_open_) [[unlikely]]
                report_second_frame_();
            is_open_ = true;
        }
        Frame(Frame const&) = delete("a frame is on the stack of one door");
        Frame& operator=(Frame const&) = delete("a frame is on the stack of one door");
        constexpr ~Frame() { is_open_ = false; }

    private:
        bool& is_open_;
    };

    T value_{};
    // True while a frame of the value is open.
    bool is_open_ = false;
};

// Count slots of the process for values that the GIL guards.  The one door exchanges the value
// of a slot, and no code of a program runs inside of it.  So no frame of the slots is ever
// open, and they keep no flag.
template <class Value, std::size_t Count>
class GilSlots final : ::foundation::Pinned<GilSlots<Value, Count>> {
public:
    // Empty slots.
    constexpr GilSlots() noexcept = default;

    // Puts a value into the slot at place, or none, and gives the one before it.  The caller
    // ends that one, because the end of a value can run code that reads the slots.  O(1).
    [[nodiscard]] constexpr ::fixy::Option<Value> exchange(GilHeld const& /*gil*/, ::fixy::Index<Count> place,
                                                           ::fixy::Option<Value> next) noexcept {
        return values_.exchange(place, std::move(next));
    }

private:
    ::fixy::FixedArray<::fixy::Option<Value>, Count> values_{};
};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[gil-entry-of-cpython]: CPython gives a table entry its arguments as addresses of its objects")
template <auto Body>
struct GilEntry final {
    // The function with the result and the arguments of Body after the proof.
    template <class Result, class... Arguments>
    [[nodiscard]] static consteval auto find_call(Result (*)(GilHeld const&, Arguments...)) noexcept {
        return &call<Result, Arguments...>;
    }

    template <class Result, class... Arguments>
    static Result call(Arguments... arguments) {
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        const GilHeld gil{};
        return Body(gil, arguments...);
    }
};

// The function that CPython calls for the function at Body.
template <auto Body>
inline constexpr auto gil_entry = GilEntry<Body>::find_call(Body);

}  // namespace crucible::vessel
