// The children of a split carry their parent's brand, and a combine
// demands that its two children agree.  The left child of one region
// and the right child of another region of the same tag satisfy the
// split relation and fail the brand check, which is what keeps two regions
// from being folded into one token.

#include <foundation/permissions/Permission.h>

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
    auto [first_left, first_right] = ::foundation::permissions::mint_permission_split<Left, Right>(
        ::foundation::permissions::mint_permission_root<Whole>());
    auto [second_left, second_right] = ::foundation::permissions::mint_permission_split<Left, Right>(
        ::foundation::permissions::mint_permission_root<Whole>());
    auto folded =
        ::foundation::permissions::mint_permission_combine<Whole>(std::move(first_left), std::move(second_right));
    (void)folded;
    return 0;
}
