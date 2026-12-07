// Two singleton roots of two child tags share the erased identity, so the
// brand check of a combine does not tell them apart.  Their parent would be
// an erased token of the parent tag, and no count stands behind it: a
// singleton root of the parent tag would then be a second erased token of
// that tag.  So two singleton roots must not be live in one body.  The body
// of the inner claim needs the outer root for the combine, so it captures
// that root by a reference that is not const, and its body gate refuses it.
// The combine also refuses children on the erased identity, but no body can
// hold two of them.
//
// The inner body is generic, and it states its result, so the gate of its
// door is the one error: no line of the body compiles.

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
    fp::with_singleton_root<Left>([](fp::ErasedPermission<Left>&& left) noexcept -> fp::ErasedPermission<Left> {
        fp::with_singleton_root<Right>([&left](auto&& right) noexcept -> fp::ErasedPermission<Right> {
            [[maybe_unused]] auto whole = fp::mint_permission_combine<Whole>(std::move(left), std::move(right));
            return std::move(right);
        });
        return std::move(left);
    });
    return 0;
}
