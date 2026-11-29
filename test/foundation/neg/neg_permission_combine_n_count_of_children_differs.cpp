// Negative-compile test. This file must fail to compile.
//
// The count of the children is a part of the split statement.  Whole states
// three children.  A combine of the first two would give the token of the
// parent while the third child lives: two owners of the region of the third
// child.
//
// Expected diagnostic: the assertion of the refusal of a split that asks for
// the statement of the parent.

#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Left;
struct Middle;
struct Right;
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Middle, Right>;
};
struct Left {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
struct Middle {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
}  // namespace

int main() {
    namespace perm = ::foundation::permissions;
    auto whole = perm::mint_permission_root<Whole>();
    auto [left, middle, right] = perm::mint_permission_split_n<Left, Middle, Right>(std::move(whole));
    auto rebuilt = perm::mint_permission_combine_n<Whole>(std::move(left), std::move(middle));
    ::foundation::linear::drop(std::move(rebuilt));
    ::foundation::linear::drop(std::move(right));
    return 0;
}
