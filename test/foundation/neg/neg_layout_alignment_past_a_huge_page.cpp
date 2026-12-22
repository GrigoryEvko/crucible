// Negative-compile test.  This file must fail to compile.
//
// Each block of more than 2 MiB starts at a whole count of 2 MiB, so the
// allocator of the base has no block at a larger alignment.  A constant layout
// at 4 MiB stops the build with a text that says so.
//
// Expected diagnostic: the text of check_block_alignment.

#include <foundation/alloc/Layout.h>

#include <cstddef>

int main() {
    auto const layout = ::foundation::alloc::Layout::of_bytes<4096, std::size_t{4} << 20>();
    return static_cast<int>(layout.bytes().raw());
}
