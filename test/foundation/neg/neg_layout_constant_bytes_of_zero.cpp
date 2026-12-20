// Layout::of_bytes<Bytes, Align>() takes at least one byte.  A block of no
// byte has no layout, so the constant layout does not compile.

#include <foundation/alloc/Layout.h>

int main() {
    auto const layout = ::foundation::alloc::Layout::of_bytes<0, 8>();
    return static_cast<int>(layout.bytes().raw());
}
