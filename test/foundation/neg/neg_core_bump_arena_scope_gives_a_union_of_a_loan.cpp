// The body of a scope gives a union that holds a loan of the arena.  The arguments of
// the union name the brand of the scope, so the result does not leave it (gate of
// foundation/core/ScopeMint.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <type_traits>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

template <class Loan>
union LoanOrNumber {
    Loan loan;
    int number;
};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const kept = ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& arena) noexcept {
        auto const loan = arena.template make<int>(alloc, 7);
        return LoanOrNumber<std::remove_const_t<decltype(loan)>>{.loan = loan};
    });
    return *kept.loan;
}
