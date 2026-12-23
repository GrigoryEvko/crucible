// A marker of a test file with the member grants_allocation calls mint_box.
// The gate of the mint takes the token of a place of storage, and only a class
// of the base states a place.  So the marker does not pass, and each allocation
// shows its token at its call site.

#include <foundation/core/Ref.h>

struct HomemadeMarker {
    using grants_allocation = void;
};

int main() {
    foundation::core::Box<int> const box = foundation::core::mint_box<int>(HomemadeMarker{}, 7);
    return *box;
}
