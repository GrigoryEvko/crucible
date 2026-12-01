// A static local of a class that holds a token by value.  The class is linear
// by its part, and the static has no frame, so no path consumes the token.
// The kind static-linear of the rule must-consume refuses the object.

#include <foundation/permissions/Permission.h>

namespace {

struct HolderTag {
    using permission_row = ::foundation::effects::Row<>;
};

template <class Token>
struct Holder {
    Token token;
};

}  // namespace

int main() {
    static Holder holder{::foundation::permissions::mint_permission_root<HolderTag>()};
    static_cast<void>(holder);
    return 0;
}
