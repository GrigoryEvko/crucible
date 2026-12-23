// A unit of the base that is no friend of the door of Paired.h calls its member, and
// builds a ViewMut of a brand that it names over a run of its own.  Paired is the one
// friend of the door, so its member is private here.

#include <foundation/core/Paired.h>

struct NamedBrand {};

int main() {
    foundation::core::View<int, 4> const view =
        foundation::core::View<int>{}.window<4>(0).expect("the View lends four elements");
    return foundation::core::ViewMut<int, NamedBrand, 4>{foundation::core::PairedFrameKeyDoor::key_(), view}
        .get(0)
        .is_some();
}
