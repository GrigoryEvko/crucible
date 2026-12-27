// The body of a scope gives a row of a table of loans.  The row names no loan in its
// own arguments, and the table that encloses it names one.  So the result does not
// leave the scope (gate of foundation/core/ScopeMint.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <type_traits>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

template <class Loan>
struct Table final {
    template <class Column>
    struct Row final {
        Loan loan;
        Column column;
    };
};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const kept = ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& arena) noexcept {
        auto const loan = arena.template make<int>(alloc, 7);
        return typename Table<std::remove_const_t<decltype(loan)>>::template Row<int>{loan, 0};
    });
    return *kept.loan;
}
