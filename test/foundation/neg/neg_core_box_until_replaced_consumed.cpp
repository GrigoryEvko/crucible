// consume moves the object out and ends the block.  The block of a Box with the word
// UntilReplaced ends only with its holder or at a replacement.

#include <foundation/core/Ref.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace core = ::foundation::core;

struct Holder {
    core::Box<int, core::UntilReplaced> part;
};

int main() {
    Holder holder{core::mint_box<int>(::foundation::effects::testing::test().alloc, 1)};
    return std::move(holder.part).consume();
}
