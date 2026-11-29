// Negative-compile test. This file must fail to compile.
//
// An n-ary split hands out one token per child, so the parent must state
// exactly those children.  Left and Right name Whole as their parent, as the
// author of a child of a different file can write it.  Whole names no child.
// The fit concept of the token form reads no statement, so the check in the
// body of split_n is what refuses the call.
//
// Expected diagnostic: the assertion of the refusal of a split that asks for
// the statement of the parent.

#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Whole {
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
    [[maybe_unused]] auto parts = perm::mint_permission_split_n<Left, Right>(std::move(whole));
    return 0;
}
