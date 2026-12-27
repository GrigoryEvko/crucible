// A class states a brand of its own that carries the mark of a life, and to() gives a
// local object of the class that brand.  The mark tells nothing about the length of the
// life, so no arena keeps the loan (life of foundation/core/Life.h).  Only the brand of
// static storage lives as long as the process, and no other class can state that.  The
// object leaves the function as a position, which names no borrow.

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};
struct[[= ::foundation::brand::life{}]] StatedLife final {};

struct Settings final {
    using brand_type = StatedLife;
    int value = 7;
};

using Loan = ::foundation::core::Ref<Settings const, StatedLife>;

static ::foundation::core::ArenaPosition<Loan, Family> keep_loan(::foundation::effects::Alloc alloc,
                                                                 ::foundation::core::BumpArena<Family>& family) {
    Settings const settings{};
    auto const kept = family.make<Loan>(alloc, ::foundation::core::to(settings));
    return family.position_of(kept).expect("the arena made the object");
}

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::BumpArena<Family> family = ::foundation::core::mint_bump_arena<Family>(Bytes{4096});
    auto const place = keep_loan(alloc, family);
    return (**family.at(place).expect("the position is of this arena")).value;
}
