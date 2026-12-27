// The tag of an arena also carries the mark of an epoch.  The brand of an epoch names one
// run, and a tag can name two arenas at one time.  So the mark proves nothing for a tag,
// and an arena keeps no loan of a second arena with its own tag (names_one_run_ of
// foundation/core/Life.h).  The object leaves the function as a position, which names no
// borrow.

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

struct[[= ::foundation::brand::arena_family_brand{}]][[= ::foundation::brand::epoch_brand{}]] MarkedTwice final {};

using Loan = ::foundation::core::Ref<int, MarkedTwice>;

static ::foundation::core::ArenaPosition<Loan, MarkedTwice>
keep_loan(::foundation::effects::Alloc alloc, ::foundation::core::BumpArena<MarkedTwice>& longer) {
    ::foundation::core::BumpArena<MarkedTwice> shorter = ::foundation::core::mint_bump_arena<MarkedTwice>(Bytes{4096});
    auto const kept = longer.make<Loan>(alloc, shorter.make<int>(alloc, 7));
    return longer.position_of(kept).expect("the arena made the object");
}

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::BumpArena<MarkedTwice> longer = ::foundation::core::mint_bump_arena<MarkedTwice>(Bytes{4096});
    auto const place = keep_loan(alloc, longer);
    return **longer.at(place).expect("the position is of this arena");
}
