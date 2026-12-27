// A named tag of a loan does not keep a local of the body out of a lent element.
//
// Violation: the element keeps a loan of the tag Family.  The body opens its own
// arena of Family, so its loan has the type of the element.  The arena ends with
// the body, and the list goes back to the caller with the loan.
//
// Expected diagnostic: the twin of the gates names LentElement of
// foundation/core/CaptureStore.h.

#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {
struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};
using Kept = ::foundation::core::Option<::foundation::core::Ref<int, Family>>;
}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::FixedList<Kept, 1> list{};
    static_cast<void>(list.append(Kept{}));
    auto const back = ::foundation::core::with_mut(std::move(list), [alloc](auto run) noexcept {
        auto own = ::foundation::core::mint_bump_arena<Family>(::foundation::core::ByteCount{4096});
        for (Kept& slot : run)
            slot.fill(own.template make<int>(alloc, 7));
    });
    return static_cast<int>(back.size());
}
