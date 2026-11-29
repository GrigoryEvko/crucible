// Negative-compile test. This file must fail to compile.
//
// split_n consumes its parent and mints one token per child.  A parent
// passed as an lvalue would stay live beside its children, so the one
// region would have two owners.  The argument-shape half of the fit
// concept refuses the lvalue.  The row half alone admits it, because
// the call names no context.
//
// Expected diagnostic: the split_n fit concept is not satisfied, and the
// shape check answers false.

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
    [[maybe_unused]] auto parts = ::foundation::permissions::mint_permission_split_n<Left, Right>(whole);
    return 0;
}
