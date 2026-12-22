#pragma once

// The algebra of the values: each node is a float of the element type, and
// each operation computes with the scalar arithmetic of the unit
// (stated_order.h).  The leaves come from copies of the inputs, which the
// kernel under test cannot reach.

#include "stated_order.h"

#include <fixy/Core.h>

#include <cstddef>

namespace crucible::test::order {

// The copies of the inputs of a call.  leaf_values(place) gives the element of
// a copy.
template <class T, class Leaves>
class ValueAlgebra {
    Leaves const& leaves_;

public:
    using Node = T;

    explicit ValueAlgebra(Leaves const& leaves CRUCIBLE_LIFETIMEBOUND) noexcept : leaves_{leaves} {}
    explicit ValueAlgebra(Leaves const&& leaves) = delete("the algebra reads the leaves after the call");

    [[nodiscard]] T leaf(Place const& place) const noexcept { return leaves_.leaf_value(place); }
    [[nodiscard]] T zero() const noexcept { return T{}; }
    [[nodiscard]] T add(T left, T right) const noexcept { return left + right; }
    [[nodiscard]] T subtract(T left, T right) const noexcept { return left - right; }
    [[nodiscard]] T multiply(T left, T right) const noexcept { return left * right; }
    [[nodiscard]] T divide(T left, T right) const noexcept { return left / right; }
    [[nodiscard]] T fuse(T left, T right, T addend) const noexcept { return ::fixy::fp::fma(left, right, addend); }
    [[nodiscard]] bool is_nan(T value) const noexcept { return ::fixy::fp::is_nan(value); }
    [[nodiscard]] T canonical_nan() const noexcept { return ::fixy::quiet_nan_of<T>; }

    [[nodiscard]] Relation compare(T left, T right) const noexcept {
        if (left < right) return Relation::Less;
        if (left > right) return Relation::Greater;
        return is_nan(left) || is_nan(right) ? Relation::Unordered : Relation::Equal;
    }
};

}  // namespace crucible::test::order
