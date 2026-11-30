// A unit of the base that is no friend of the door of KeyedMint.h calls its
// member, and builds a ViewMut of a brand that it names over a run of its own.
// The mint of a holder of its own key, the holder key and the holder template
// Keyed are the friends of the door, so its member is private here.

#include <foundation/core/KeyedMint.h>
#include <foundation/core/List.h>

struct NamedBrand {};

int main() {
    foundation::core::View<int, 4> const view =
        foundation::core::View<int>{}.window<4>(0).expect("the View lends four elements");
    return foundation::core::ViewMut<int, NamedBrand, 4>{foundation::core::KeyedMintFrameKeyDoor::key_(), view}
        .get(0)
        .is_some();
}
