// mint_box takes the token of a place of storage first, so each allocation
// shows at its call site.  The IO capability is not a place, and the gate of
// the mint refuses it.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

int main() {
    auto held = ::foundation::core::mint_box<int>(::foundation::effects::testing::test().io, 3);
    return *held;
}
