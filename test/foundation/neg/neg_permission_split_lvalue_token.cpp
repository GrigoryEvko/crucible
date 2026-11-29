// Every mint consumes the tokens it is given, so a permission passed as
// an lvalue is not a split argument: the argument-shape concept on the
// one split template is not satisfied, and the note shows the shape
// check answering false for the lvalue.

#include <foundation/permissions/Permission.h>

#include <type_traits>

namespace {
struct Left;
struct Right;
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct Left {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
}  // namespace

int main() {
    auto whole = ::foundation::permissions::mint_permission_root<Whole>();
    [[maybe_unused]] auto halves = ::foundation::permissions::mint_permission_split<Left, Right>(whole);
    return 0;
}
