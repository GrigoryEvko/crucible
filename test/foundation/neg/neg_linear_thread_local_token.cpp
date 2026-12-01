// A token of thread storage duration.  The end of the thread ends it, and no
// path of a body reaches that end, so no path consumes the token.  The kind
// static-linear of the rule must-consume refuses the object.

#include <foundation/permissions/Permission.h>

namespace {

struct ThreadTag {
    using permission_row = ::foundation::effects::Row<>;
};

}  // namespace

int main() {
    thread_local auto token = ::foundation::permissions::mint_permission_root<ThreadTag>();
    static_cast<void>(token);
    return 0;
}
