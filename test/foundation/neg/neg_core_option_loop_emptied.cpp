// A loop over an Option of a block would name the block past each read of
// its state, and a reset of the Option in the body would give its storage
// back under the cursor.  An emptied Option has no loop, and its payload reads
// through the match.

#include <foundation/AlignedBytes.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

int main() {
    fc::Option<::foundation::AlignedBytes<64>> held =
        fc::Option<::foundation::AlignedBytes<64>>::some(::foundation::mint_aligned_bytes_zeroed(
            ::foundation::effects::testing::test().alloc, ::foundation::alloc::BlockBytes<64>::constant<64>()));
    std::size_t total = 0;
    for (::foundation::AlignedBytes<64> const& block : held) {
        total += block.size();
    }
    return total == 64 ? 0 : 1;
}
