// Negative-compile test. This file must fail to compile.
//
// A child states one parent.  Other names Left and Right as its children,
// as the author of a parent of a different file can write it.  Left and
// Right name Whole.  So the halves of a split of Whole do not combine into
// Other.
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
struct Other {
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
    namespace perm = ::foundation::permissions;
    auto whole = perm::mint_permission_root<Whole>();
    auto [left, right] = perm::mint_permission_split<Left, Right>(std::move(whole));
    [[maybe_unused]] auto rebuilt = perm::mint_permission_combine<Other>(std::move(left), std::move(right));
    return 0;
}
