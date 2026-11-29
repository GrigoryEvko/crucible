// Negative-compile test. This file must fail to compile.
//
// A split is only as sound as its statement.  No tag here states a split:
// Whole names no child, and Left and Right name no parent.  So the token
// split refuses to mint two subregion tokens out of the parent.
//
// Expected diagnostic: the two assertions of the refusal of a split, one for
// the parent and one for the children.

#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
};
struct Left {
    using permission_row = ::foundation::effects::Row<>;
};
struct Right {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    auto whole = ::foundation::permissions::mint_permission_root<Whole>();
    [[maybe_unused]] auto halves = ::foundation::permissions::mint_permission_split<Left, Right>(std::move(whole));
    return 0;
}
