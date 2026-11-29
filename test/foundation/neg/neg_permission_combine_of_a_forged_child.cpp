// Negative-compile test. This file must fail to compile.
//
// A class of this file states that Victim is its parent.  Victim is the tag
// of a different owner, and it states its own children.  A root mint gives a
// token of the class, because a root mint takes each tag.  A combine of that
// token into Victim would then give a token of a tag that the class does not
// own.  The statement of a child alone is no split: the parent does not
// name the class.
//
// Expected diagnostic: the assertion of the refusal of a split that asks for
// the statement of the parent.

#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace owner {
struct Left;
struct Right;
struct Victim {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct Left {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Victim;
};
struct Right {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Victim;
};
}  // namespace owner

namespace {
struct Forged {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = owner::Victim;
};
}  // namespace

int main() {
    namespace perm = ::foundation::permissions;
    auto forged = perm::mint_permission_root<Forged>();
    auto victim = perm::mint_permission_combine_n<owner::Victim>(std::move(forged));
    ::foundation::linear::drop(std::move(victim));
    return 0;
}
