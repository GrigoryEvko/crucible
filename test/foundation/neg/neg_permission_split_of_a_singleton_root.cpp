// The singleton root of a tag is on the erased identity, and the live count
// of its tag stands behind it.  Its children would be erased tokens of the
// child tags, and no count stands behind them: a singleton root of a child
// tag would then be a second erased token of that tag.  So the split
// refuses a parent on the erased identity.

#include <foundation/permissions/Permission.h>

#include <type_traits>

// The parent is a singleton root, so its tag has a stable identity and
// external linkage.
namespace neg_permission_split_of_a_singleton_root_types {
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
}  // namespace neg_permission_split_of_a_singleton_root_types

using namespace neg_permission_split_of_a_singleton_root_types;

int main() {
    ::foundation::permissions::with_singleton_root<Whole>(
        [](::foundation::permissions::ErasedPermission<Whole>&& root) noexcept {
            [[maybe_unused]] auto halves =
                ::foundation::permissions::mint_permission_split<Left, Right>(std::move(root));
            return std::move(root);
        });
    return 0;
}
