// A body of the frame door of a keyed holder of a FixedArray that can throw.
// The compiler orders the refused twin of the door below the door, so the
// twin binds to this body and gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

int main() {
    auto holder = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    holder.with_mut([](auto run) { static_cast<void>(run.size()); });
    return holder.read(::foundation::core::index<0>());
}
