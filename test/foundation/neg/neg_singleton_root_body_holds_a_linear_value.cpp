// The door of a claim calls its body with no consume of the captures of the
// body.  A body that holds a linear value by value would end that value with
// no door.  The deleted twin of the door refuses such a body, and gives its
// reason.

#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <utility>

// The tags have a stable identity, so only the body is refused.
namespace neg_singleton_root_body_holds_a_linear_value_types {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct Kept {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace neg_singleton_root_body_holds_a_linear_value_types

using namespace neg_singleton_root_body_holds_a_linear_value_types;

int main() {
    auto kept = ::foundation::permissions::mint_permission_root<Kept>();
    ::foundation::permissions::with_singleton_root<Region>(
        [held = std::move(kept)](::foundation::permissions::ErasedPermission<Region>&& root) noexcept {
            return std::move(root);
        });
    return 0;
}
