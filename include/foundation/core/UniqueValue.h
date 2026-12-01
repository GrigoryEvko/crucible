#pragma once

// A value that one holder has.
//
// UniqueValue<T> holds a value whose copy and end are those of its bytes.  A
// move gives the value to the target and leaves T{} in the source, and no copy
// exists.  So one value that a door gives, such as the node of one push into a
// queue, stays in one place when the class that holds it moves, and the
// moved-from holder holds the empty value.  A class that holds such a value
// defaults its own moves.
//
// The move and the end run no code of a caller.  The move copies the bytes of
// T and starts a copy of the empty value in the source, and the end of T is no
// code.  The empty value is T{} of a constant evaluation, so no default
// constructor of T runs while a program runs: such a constructor could be code
// of a caller, and a door that reads MoveRunsCode would then run it with no
// guard.  The doors start a new T in place of the old one and never assign a
// T, because a sealed T (foundation/ByteSeal.h) has a user-provided
// assignment.  The class states T
// as the type of its code (runs_code_of), so the walk of MoveRunsCode
// (foundation/core/Owner.h) reads it as T.  A class that holds only such values
// and trivial parts then moves on the fast arm of each door that reads
// MoveRunsCode.
//
// The move constructor is user-provided, so the ABI passes the class by value
// in memory.  The class is not trivially copyable, so no byte route builds a
// second copy of the value.

#include <new>
#include <type_traits>

namespace foundation::core {

// A payload of a UniqueValue: a type whose copy and end are those of its bytes,
// and whose value-initialized object is the empty value, a constant.
template <class T>
concept UniqueValuePayload = std::is_trivially_copy_constructible_v<T> && std::is_trivially_destructible_v<T>
                          && std::is_nothrow_default_constructible_v<T>
                          && requires { typename std::bool_constant<(static_cast<void>(T{}), true)>; };

template <UniqueValuePayload T>
class [[nodiscard]] UniqueValue {
    T value_{};

    // The empty value, from a constant evaluation of T{}.  A move copies it
    // into the source, so no default constructor of T runs then.  The call is
    // an immediate invocation, so the compiler writes its constant bytes.
    [[nodiscard]] static consteval T empty_() noexcept { return T{}; }

    // Starts a copy of value in place of the old value, whose end is no code.
    constexpr void start_(T const& value) noexcept { ::new(static_cast<void*>(&value_)) T(value); }

public:
    // The type of the code of the move, of the end and of the assignment
    // (stated_code_of_ of foundation/core/Owner.h).  The assignment starts a copy
    // of a T in place and assigns none.
    using runs_code_of = T;

    constexpr UniqueValue() noexcept = default;
    constexpr explicit UniqueValue(T const& value) noexcept : value_{value} {}

    UniqueValue(UniqueValue const&) = delete("a value has one holder: a copy would give it a second one");
    UniqueValue& operator=(UniqueValue const&) = delete("a value has one holder: a copy would give it a second one");
    constexpr UniqueValue(UniqueValue&& other) noexcept : value_{other.value_} { other.start_(empty_()); }

    // The source gives its value up before the target takes it, so a self move
    // keeps the value.
    constexpr UniqueValue& operator=(UniqueValue&& other) noexcept {
        T const taken = other.value_;
        other.start_(empty_());
        start_(taken);
        return *this;
    }
    ~UniqueValue() = default;

    // The value, or T{} in a holder that a move emptied.  Complexity: one copy
    // of T.
    [[nodiscard]] constexpr T value() const noexcept { return value_; }
};

}  // namespace foundation::core
