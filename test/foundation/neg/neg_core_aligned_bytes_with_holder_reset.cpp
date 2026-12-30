// reset() ends the block while its holder lives on.  A block with the word WithHolder
// ends only with its holder, so it has no reset().

#include <foundation/AlignedBytes.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

struct Holder {
    ::foundation::AlignedBytes<64, core::WithHolder> part;
};

int main() {
    Holder holder{::foundation::mint_aligned_bytes(::foundation::effects::testing::test().alloc,
                                                   ::foundation::alloc::BlockBytes<64>::constant<100>())
                      .fill(1)};
    holder.part.reset();
    return static_cast<int>(holder.part.size());
}
