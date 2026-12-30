// A Box with the word WithHolder ends with its holder.  A build of a Box of a
// function would take the block out of the holder, so it does not compile.

#include <foundation/core/Ref.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace core = ::foundation::core;

struct Holder {
    core::Box<int, core::WithHolder> part;
};

int main() {
    Holder holder{core::mint_box<int>(::foundation::effects::testing::test().alloc, 1)};
    core::Box<int> const out{std::move(holder.part)};
    return *out;
}
