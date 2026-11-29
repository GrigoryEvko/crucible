// Negative-compile test. This file must fail to compile.
//
// combine_n consumes the children and rebuilds their parent.  A child
// passed as an lvalue would stay live beside the rebuilt parent, so the
// one region would have two owners.  The argument-shape half of the fit
// concept refuses the lvalue.  The row half alone admits it, because the
// call names no context.
//
// Expected diagnostic: the combine_n fit concept is not satisfied, and
// the shape check answers false.

#include <foundation/permissions/Permission.h>

#include <tuple>
#include <type_traits>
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
    auto parts = perm::mint_permission_split_n<Left, Right>(perm::mint_permission_root<Whole>());
    auto& [left, right] = parts;
    [[maybe_unused]] auto rebuilt = perm::mint_permission_combine_n<Whole>(left, std::move(right));
    return 0;
}
