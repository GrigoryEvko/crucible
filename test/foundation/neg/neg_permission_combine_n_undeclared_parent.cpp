// Negative-compile test. This file must fail to compile.
//
// An n-ary combine rebuilds a parent from its children, so the tags must
// state that the parent splits into exactly those children.  The children
// here come from a split of Whole, and the combine asks for Other.  Other
// names no child, and the children name Whole.  The check in the body of
// combine_n is what refuses the call.
//
// Expected diagnostic: the two assertions of the refusal of a split, one for
// the parent and one for the children.

#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Left;
struct Right;
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct Other {
    using permission_row = ::foundation::effects::Row<>;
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
    namespace perm = ::foundation::permissions;
    auto whole = perm::mint_permission_root<Whole>();
    auto [left, right] = perm::mint_permission_split_n<Left, Right>(std::move(whole));
    [[maybe_unused]] auto rebuilt = perm::mint_permission_combine_n<Other>(std::move(left), std::move(right));
    return 0;
}
