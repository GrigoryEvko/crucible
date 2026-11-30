// A unit of the base that is no friend of the door of KeyedMint.h calls its
// member for the proof of a brand that it names, so it could build a holder of
// that brand outside a mint.  The mint of a holder of its own key, the holder
// key and the holder template Keyed are the friends of the door, so its member
// is private here.

#include <foundation/core/KeyedMint.h>

struct NamedBrand final {};

int main() {
    auto const proof = foundation::core::KeyedMintFrameKeyDoor::proof_<NamedBrand>();
    static_cast<void>(proof);
    return 0;
}
