// Negative-compile test. This file must fail to compile.
//
// Folding two tokens of one tag back into a parent would require two
// owners of one region to have existed.  A brand names a mint site, not
// a mint call, so two root mints through one site give two tokens of one
// tag and one brand, and the brand agreement admits them.  The parent
// here states the same tag two times as its children, and the distinctness
// check in the body of combine_n is what refuses the call.
//
// Expected diagnostic: the static_assert in mint_permission_combine_n
// that asks for pairwise distinct child tags.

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

// One mint site, so both calls return one type.
[[nodiscard]] auto mint_half() noexcept { return ::foundation::permissions::mint_permission_root<Half>(); }
}  // namespace

int main() {
    namespace perm = ::foundation::permissions;
    auto first = mint_half();
    auto second = mint_half();
    [[maybe_unused]] auto rebuilt = perm::mint_permission_combine_n<Whole>(std::move(first), std::move(second));
    return 0;
}
