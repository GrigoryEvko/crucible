// A body of the frame door of a keyed holder of a FixedArray captures an object
// that holds a reference to the holder.  A function that the body calls could
// then open a second frame of the holder.  The walk of the gate reads the
// parts of each capture through references and pointers, so it finds the key
// of the holder, and the gate refuses the body.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

namespace {

template <class HolderRef>
struct Reach {
    HolderRef holder;
};

}  // namespace

int main() {
    auto holder = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    Reach<decltype(holder)&> const reach{holder};
    holder.with_mut([&reach](auto run) noexcept {
        static_cast<void>(reach);
        static_cast<void>(run.size());
    });
    return holder.read(::foundation::core::index<0>());
}
