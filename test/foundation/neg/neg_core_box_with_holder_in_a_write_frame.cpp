// The write frame of a Box takes the Box and gives it back.  A Box that ends with
// its holder does not move into the frame.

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
    core::with_mut(std::move(holder.part), [](int& value) noexcept { value = 2; });
    return *holder.part;
}
