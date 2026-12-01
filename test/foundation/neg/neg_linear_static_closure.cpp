// A static local closure that captures a token by value.  The closure is
// linear by its capture, and the static has no frame, so no path consumes the
// token.  The kind static-linear of the rule must-consume refuses the object.

#include <foundation/permissions/Permission.h>

namespace {

struct ClosureTag {
    using permission_row = ::foundation::effects::Row<>;
};

}  // namespace

int main() {
    static auto const reader = [token = ::foundation::permissions::mint_permission_root<ClosureTag>()]() noexcept {
        static_cast<void>(token);
    };
    reader();
    return 0;
}
