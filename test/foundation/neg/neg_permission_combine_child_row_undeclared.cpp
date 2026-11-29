// Negative-compile test. This file must fail to compile.
//
// Every tag a combine names needs an effect row.  The parent tag of the
// combine here declares no row, so nothing says which contexts may own
// the region the combine rebuilds.  The token form of the combine
// compares no row in its fit concept, so the row check in the body is
// what refuses the call.
//
// The halves come from a split of Whole and name Whole as their parent.
// No token of a child of a parent with no row exists, because no mint
// gives a token of that parent.  So the refusal of the split is a second
// error of this file.
//
// Expected diagnostic: the static_assert in mint_permission_combine that
// asks for a row on every tag the combine names, and the assertion of the
// refusal of a split that asks for the statement of each child.

#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Left;
struct Right;
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct RowlessWhole {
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
    [[maybe_unused]] auto rebuilt = perm::mint_permission_combine<RowlessWhole>(std::move(left), std::move(right));
    return 0;
}
