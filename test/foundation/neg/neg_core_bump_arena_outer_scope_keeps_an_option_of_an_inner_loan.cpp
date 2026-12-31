// An object in the arena of an outer call holds a loan of the arena of an inner call in an
// Option.  The inner arena ends first, so the loan would dangle.  The Option names the
// inner call in its argument, and that call does not outlive the outer arena, so the outer
// arena refuses the Option as it refuses the bare loan.

#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    return ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [alloc](auto& outer) noexcept -> int {
        return ::foundation::core::with_bump_arena(
            alloc, Bytes{4096}, [alloc, &outer]<class Inner>(Inner& inner) noexcept -> int {
                using Loan = ::foundation::core::Ref<int, typename Inner::brand_type>;
                using MaybeLoan = ::foundation::core::Option<Loan>;
                Loan const loan = inner.template make<int>(alloc, 7);
                static_cast<void>(outer.template make<MaybeLoan>(alloc, MaybeLoan::some(loan)));
                return *loan;
            });
    });
}
