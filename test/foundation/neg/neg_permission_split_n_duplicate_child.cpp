// Negative-compile test. This file must fail to compile.
//
// An n-ary split hands out one token per child, so two children of one
// tag would be two owners of one region.  The parent here states the
// same tag two times as its children, and the distinctness check in the
// body of split_n refuses it.
//
// Expected diagnostic: the static_assert in mint_permission_split_n that
// asks for pairwise distinct child tags.

#include <foundation/permissions/Permission.h>

#include <type_traits>
#include <utility>

namespace {
struct Half;
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Half, Half>;
};
struct Half {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
}  // namespace

int main() {
    namespace perm = ::foundation::permissions;
    auto whole = perm::mint_permission_root<Whole>();
    [[maybe_unused]] auto parts = perm::mint_permission_split_n<Half, Half>(std::move(whole));
    return 0;
}
