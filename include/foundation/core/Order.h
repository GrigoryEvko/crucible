#pragma once

// The orders of the base, as types.
//
//   Ascending             a smaller value stands first
//   Descending            a larger value stands first, the reverse of Ascending
//   OrderOf<Order, T>     true when the class Order states that it is a strict
//                         total order of the values of T
//   ByElement             the key of an element that is the element itself
//
// A sort, a lattice, a counter and an ordered log take their order as a type.
// An order holds nothing, so it takes no byte of its owner, and each call of it
// gives the same answer for the same two values.
//
// Statement
//   The compiler reads the signature of an order and not its laws.  A function
//   with <= in place of < has the same signature, and it puts two equal values
//   each before the other.  So an order makes a statement in its class:
//
//     struct ByPriority final {
//         static constexpr total_order_statement states_total_order{};
//         constexpr bool operator()(Task const& left, Task const& right) const noexcept;
//     };
//
//   The statement says that the order is strict and total: no value stands
//   before itself, of two different values exactly one stands before the
//   other, and the order is transitive.  A class with no statement is no
//   OrderOf, so std::less and a lambda are none.  A less function of a sort
//   can be a weak order, and foundation/core/Sort.h states its own gate.
//
// Values
//   Ascending and Descending order an integer, an enumeration, a float, a
//   double, and a class whose <=> gives std::strong_ordering, which is the
//   statement of the language for a total order.  A float takes the total order
//   of IEEE 754: -NaN, -inf, the negative numbers, -0, +0, the positive
//   numbers, +inf, +NaN, and two NaNs of one sign by their payloads.  So a NaN
//   has one place, and -0 stands before +0.

#include <foundation/Platform.h>

#include <compare>
#include <concepts>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

// The statement of a class that it is a strict total order of the values that
// it takes (the statement above).
struct total_order_statement final {};

namespace detail {

// True for a class that states a total order.
template <class Order>
concept StatesTotalOrder = requires {
    { Order::states_total_order } -> std::same_as<total_order_statement const&>;
};

}  // namespace detail

// The key of the total order of IEEE 754: a signed integer whose order is
// the total order of the float.  A negative float has each bit below its
// sign bit inverted, so a larger magnitude gives a smaller key.
[[nodiscard]] constexpr std::int32_t encode_total_order_key(float value) noexcept {
    auto const bits = __builtin_bit_cast(std::int32_t, value);
    return bits ^ static_cast<std::int32_t>(static_cast<std::uint32_t>(bits >> 31) >> 1);
}

[[nodiscard]] constexpr std::int64_t encode_total_order_key(double value) noexcept {
    auto const bits = __builtin_bit_cast(std::int64_t, value);
    return bits ^ static_cast<std::int64_t>(static_cast<std::uint64_t>(bits >> 63) >> 1);
}

// A number that Ascending orders: an integer other than bool, an enumeration,
// a float or a double.
template <class T>
concept AscendingElement = (std::is_integral_v<T> && !std::same_as<T, bool>) || std::is_enum_v<T>
                        || std::same_as<T, float> || std::same_as<T, double>;

// A class whose own <=> states a total order.
template <class T>
concept StronglyOrderedClass = std::is_class_v<T> && requires(T const& left, T const& right) {
    { left <=> right } noexcept -> std::same_as<std::strong_ordering>;
};

// The order in which a smaller value stands first.
struct Ascending {
    static constexpr total_order_statement states_total_order{};

    template <class T>
        requires AscendingElement<T> || StronglyOrderedClass<T>
    [[nodiscard]] constexpr bool operator()(T const& left, T const& right) const noexcept {
        if constexpr (std::same_as<T, float> || std::same_as<T, double>) {
            return encode_total_order_key(left) < encode_total_order_key(right);
        } else if constexpr (StronglyOrderedClass<T>) {
            return (left <=> right) < 0;
        } else {
            return left < right;
        }
    }
};

// The order in which a larger value stands first.
struct Descending {
    static constexpr total_order_statement states_total_order{};

    template <class T>
        requires AscendingElement<T> || StronglyOrderedClass<T>
    [[nodiscard]] constexpr bool operator()(T const& left, T const& right) const noexcept {
        return Ascending{}(right, left);
    }
};

// An order of the values of T: a class that holds nothing, that states a total
// order, and whose call takes two values and gives a bool with no throw.
template <class Order, class T>
concept OrderOf = std::is_empty_v<Order> && std::is_nothrow_default_constructible_v<Order>
               && detail::StatesTotalOrder<Order> && requires(Order const& order, T const& left, T const& right) {
                      { order(left, right) } noexcept -> std::same_as<bool>;
                  };

// The key of an element that is the element itself, for an owner that orders
// its elements by a key.
struct ByElement {
    template <class T>
    [[nodiscard]] constexpr T const& operator()(T const& element CRUCIBLE_LIFETIMEBOUND) const noexcept {
        return element;
    }
    template <class T>
    void operator()(T const&& element) const =
        delete("the key is the element, and a temporary element ends with the full expression");
};

}  // namespace foundation::core
