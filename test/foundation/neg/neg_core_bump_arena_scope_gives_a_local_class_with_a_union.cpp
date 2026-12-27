// The body of a scope gives an object of a local class, and an unnamed union of the
// class holds a loan of the arena.  The walk reads the members of a local class and of
// a union in it, so the result does not leave the scope (gate of
// foundation/core/ScopeMint.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <type_traits>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const kept = ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& arena) noexcept {
        auto const loan = arena.template make<int>(alloc, 7);
        using Loan = std::remove_const_t<decltype(loan)>;
        struct LoanOrNumber {
            union {
                Loan held;
                int number;
            };
        };
        return LoanOrNumber{.held = loan};
    });
    return *kept.held;
}
