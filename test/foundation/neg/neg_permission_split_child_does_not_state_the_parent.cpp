// Negative-compile test. This file must fail to compile.
//
// A split statement is two statements: the parent names its children, and
// each child names its parent.  Whole names Left and Right here, as the
// author of a parent of a different file can write it.  Right names no
// parent, so Whole does not take it.
//
// Expected diagnostic: the assertion of the refusal of a split that asks for
// the statement of each child.

#include <foundation/permissions/Permission.h>

#include <utility>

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
};
}  // namespace

int main() {
    namespace perm = ::foundation::permissions;
    auto whole = perm::mint_permission_root<Whole>();
    [[maybe_unused]] auto halves = perm::mint_permission_split<Left, Right>(std::move(whole));
    return 0;
}
