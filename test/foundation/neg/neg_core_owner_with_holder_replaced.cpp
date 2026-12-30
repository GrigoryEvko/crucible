// A Box with the word WithHolder takes no new block after its build, so an
// assignment of a Box of a function does not compile.

#include <foundation/core/Ref.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

struct Holder {
    core::Box<int, core::WithHolder> part;
};

int main() {
    Holder holder{core::mint_box<int>(::foundation::effects::testing::test().alloc, 1)};
    holder.part = core::mint_box<int>(::foundation::effects::testing::test().alloc, 2);
    return *holder.part;
}
