// The body of a scope gives a cell whose argument is the reflection of the type of a
// loan.  No type argument names the brand of the scope, and the member of the cell
// holds the loan.  So the result does not leave the scope (gate of
// foundation/core/ScopeMint.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <meta>
#include <type_traits>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

template <std::meta::info Held>
struct Cell final {
    typename[:Held:] held;
};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const kept = ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& arena) noexcept {
        auto const loan = arena.template make<int>(alloc, 7);
        return Cell<^^std::remove_const_t<decltype(loan)>>{loan};
    });
    return *kept.held;
}
