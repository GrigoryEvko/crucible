// Negative-compile test.  This file must fail to compile.
//
// A block has the alignment of its type, and the allocator of the base has no
// block at an alignment past 2 MiB.  The count of the bytes of a block at 4 MiB
// stops the build with a text that says so, before any mint of a block.
//
// Expected diagnostic: the text of check_block_alignment.

#include <foundation/AlignedBytes.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

int main() {
    using Bytes = ::foundation::alloc::BlockBytes<std::size_t{4} << 20>;
    auto const block =
        ::foundation::mint_aligned_bytes_zeroed(::foundation::effects::testing::test().alloc, Bytes::constant<4096>());
    return static_cast<int>(block.size());
}
