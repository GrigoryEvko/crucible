// An object in an arena of a family keeps a loan of the arena of a call.  The arena of
// the family lives past the call, so the loan would dangle.  A tag names no call, so
// no order holds between the two (foundation/core/Life.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::BumpArena<Family> arena = ::foundation::core::mint_bump_arena<Family>(Bytes{4096});
    return ::foundation::core::with_bump_arena(
        alloc, Bytes{4096}, [alloc, &arena]<class Inner>(Inner& inner) noexcept -> int {
            using Loan = ::foundation::core::Ref<int, typename Inner::brand_type>;
            Loan const loan = inner.template make<int>(alloc, 7);
            static_cast<void>(arena.make<Loan>(alloc, loan));
            return *loan;
        });
}
