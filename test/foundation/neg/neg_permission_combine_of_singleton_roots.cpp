// Two singleton roots of two child tags share the erased identity, so the
// brand check of a combine does not tell them apart.  Their parent would be
// an erased token of the parent tag, and no count stands behind it: a
// singleton root of the parent tag would then be a second erased token of
// that tag.  So the combine refuses children on the erased identity.

#include <foundation/permissions/Permission.h>

#include <type_traits>

// The children are singleton roots, so each tag has a stable identity and
// external linkage.
namespace neg_permission_combine_of_singleton_roots_types {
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
}  // namespace neg_permission_combine_of_singleton_roots_types

using namespace neg_permission_combine_of_singleton_roots_types;

int main() {
    namespace fp = ::foundation::permissions;
    fp::with_singleton_root<Left>([](fp::ErasedPermission<Left>&& left) noexcept {
        return fp::with_singleton_root<Right>([&left](fp::ErasedPermission<Right>&& right) noexcept {
            [[maybe_unused]] auto whole = fp::mint_permission_combine<Whole>(std::move(left), std::move(right));
            return ::foundation::core::Record{std::move(left), std::move(right)};
        });
    });
    return 0;
}
