// A Box holds a keyed holder of a FixedArray, and a body of the frame door of
// the holder captures the Box by reference.  The body could end the Box, and
// the run of the frame would then lie in freed storage.  The Box names the
// holder as its argument, so the walk of the gate reaches the key of the holder
// through the Box, and the gate of the key refuses the body.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

namespace {

struct HeldBrand final {};
using Held = core::Keyed<core::FixedArray<int, 8>, HeldBrand>;

}  // namespace

int main() {
    auto box = core::mint_box<Held>(::foundation::effects::testing::test().alloc);
    Held& held = *box;
    held.with_mut([&box](auto run) noexcept {
        static_cast<void>(box);
        static_cast<void>(run.size());
    });
    return 0;
}
