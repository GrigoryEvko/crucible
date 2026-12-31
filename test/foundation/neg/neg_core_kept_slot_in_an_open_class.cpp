// A slot in a class that each caller can build.  An object of the class on a frame would keep its
// share for ever, so each constructor of the class must take the build key of an arena.

#include "../shared_arena_rig.h"

namespace {
struct Open final {
    Open() noexcept : compiled{::foundation::core::kept_slot_key<Open, NodeTag>{}, *this} {}
    KernelSlot compiled;
};
}  // namespace

int main() {
    Open const open{};
    return open.compiled.is_published() ? 1 : 0;
}
