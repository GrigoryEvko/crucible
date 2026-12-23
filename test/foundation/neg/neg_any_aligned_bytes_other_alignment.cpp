// Negative-compile test.  This file must fail to compile.
//
// The type of an owner of a run-time alignment states the least alignment of its
// block, and a door reads that fact with no test.  A block at 64 does not have the
// alignment 256, so the owner does not take it.
//
// Expected diagnostic: no constructor takes the block.

#include <foundation/AlignedBytes.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

int main() {
    using Bytes = ::foundation::alloc::BlockBytes<64>;
    ::foundation::AnyAlignedBytes<256> const held{
        ::foundation::mint_aligned_bytes_zeroed(::foundation::effects::testing::test().alloc, Bytes::constant<128>())};
    return held.view().size() == 128 ? 0 : 1;
}
