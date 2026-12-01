// A token of static storage duration at namespace scope.  A linear token has
// one owner that ends it on a path of a body, but a static has no frame: no
// path consumes it, and no fork tree shows it.  The kind static-linear of the
// rule must-consume refuses the object.

#include <foundation/permissions/Permission.h>

namespace {

struct StaticTag {
    using permission_row = ::foundation::effects::Row<>;
};

[[maybe_unused]] auto g_token = ::foundation::permissions::mint_permission_root<StaticTag>();

}  // namespace

int main() { return 0; }
