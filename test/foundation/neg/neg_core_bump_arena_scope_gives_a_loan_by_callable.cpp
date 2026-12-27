// The body of a scope gives a class whose argument is a callable, and the member of the
// class has the type that the callable gives.  The callable names the loan in its
// result alone, so the walk reads the member, and the result does not leave the scope
// (gate of foundation/core/ScopeMint.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <type_traits>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

template <auto Make>
struct Made final {
    decltype(Make()) held;
};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const kept = ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& arena) noexcept {
        auto const loan = arena.template make<int>(alloc, 7);
        using Loan = std::remove_const_t<decltype(loan)>;
        return Made<[] -> Loan { ::foundation::core::unreachable(); }>{loan};
    });
    return *kept.held;
}
