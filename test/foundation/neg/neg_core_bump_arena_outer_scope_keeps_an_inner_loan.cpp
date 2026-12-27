// An object in the arena of an outer call keeps a loan of the arena of an inner call.
// The inner arena ends first, so the loan would dangle.  The body of the inner call
// captures the outer arena, so the outer call encloses the inner one, and nothing
// shows the order in the other direction (foundation/core/Life.h).

#include <foundation/core/BumpArena.h>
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
                Loan const loan = inner.template make<int>(alloc, 7);
                static_cast<void>(outer.template make<Loan>(alloc, loan));
                return *loan;
            });
    });
}
