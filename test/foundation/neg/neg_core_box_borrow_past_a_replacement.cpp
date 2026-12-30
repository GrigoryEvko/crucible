// The replacement ends the object of a member with the word UntilReplaced, so a
// borrow of the old object has no use after it.

#include <foundation/core/Ref.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

struct Holder {
    core::Box<int, core::UntilReplaced> part;
};

int main() {
    Holder holder{core::mint_box<int>(::foundation::effects::testing::test().alloc, 1)};
    int const& old = *holder.part;
    holder.part = core::mint_box<int>(::foundation::effects::testing::test().alloc, 2);
    return old;
}
