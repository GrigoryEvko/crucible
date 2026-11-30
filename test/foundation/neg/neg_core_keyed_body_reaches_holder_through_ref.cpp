// A body of the frame door of a keyed holder of a FixedArray opens a second
// frame of the holder through a Ref of the holder.  The Ref is a borrow of the
// holder, so the walk of the gate reads the holder behind it, and the gate of
// the key refuses a body that reaches it.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Ref.h>

int main() {
    auto holder = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    auto const alias = ::foundation::core::to(holder);
    holder.with_mut([&alias](auto outer) noexcept {
        (*alias).with_mut([](auto inner) noexcept { static_cast<void>(inner.size()); });
        static_cast<void>(outer.size());
    });
    return holder.read(::foundation::core::index<0>());
}
