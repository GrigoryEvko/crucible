// Negative-compile test. This file must fail to compile.
//
// The order of the children is a part of the split statement.  Whole states
// Left and then Right.  A split into Right and then Left names a different
// list, so the parent does not state it.
//
// Expected diagnostic: the assertion of the refusal of a split that asks for
// the statement of the parent, with the two lists in its note.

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
    using permission_parent = Whole;
};
}  // namespace

int main() {
    namespace perm = ::foundation::permissions;
    auto whole = perm::mint_permission_root<Whole>();
    [[maybe_unused]] auto parts = perm::mint_permission_split_n<Right, Left>(std::move(whole));
    return 0;
}
