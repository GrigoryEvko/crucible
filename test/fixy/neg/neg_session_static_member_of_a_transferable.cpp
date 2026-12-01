// A static data member of a token of a session payload.  The token does not
// travel with a value of the class, and the member has no frame, so no path
// consumes it.  The kind static-linear of the rule must-consume refuses the
// member at its declaration.  The rule reads the class of the token when the
// unit completes it, here through the size in main.

#include <fixy/session/Flow.h>

namespace {

struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct RegionBrand {};

using Token = ::fixy::session::Transferable<int, Region, RegionBrand>;

struct HoldsStatic {
    static Token token;
    int value = 0;
};

}  // namespace

int main() {
    HoldsStatic const holder{};
    return sizeof(Token) > sizeof(int) ? holder.value : 1;
}
