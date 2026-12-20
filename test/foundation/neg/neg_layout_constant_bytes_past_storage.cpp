// Layout::of_bytes<Bytes, Align>() takes bytes whose storage, rounded up to
// the alignment with alignment - 1 bytes more, fits kMaxBlockBytes.  The
// bound at an alignment of 64 adds 63 bytes past it, so the constant layout
// does not compile.

#include <foundation/alloc/Layout.h>

int main() {
    auto const layout = ::foundation::alloc::Layout::of_bytes<::foundation::alloc::kMaxBlockBytes, 64>();
    return static_cast<int>(layout.bytes().raw());
}
