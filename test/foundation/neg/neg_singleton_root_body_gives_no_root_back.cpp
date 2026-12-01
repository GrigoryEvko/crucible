// The body of a claim of a singleton root gives the root back, so the door
// ends the claim.  A body that drops the root and gives a value with no root
// would leave the claim with no end, and the tag taken.  The deleted twin of
// the door refuses such a body, and gives its reason.

#include <foundation/Linear.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <utility>

// The tag has a stable identity, so only the body is refused.
namespace neg_singleton_root_body_gives_no_root_back_types {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace neg_singleton_root_body_gives_no_root_back_types

using neg_singleton_root_body_gives_no_root_back_types::Region;

int main() {
    ::foundation::permissions::with_singleton_root<Region>(
        [](::foundation::permissions::ErasedPermission<Region>&& root) noexcept {
            ::foundation::linear::drop(std::move(root));
            return 1;
        });
    return 0;
}
