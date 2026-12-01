// The body of a claim of a singleton root gives back the root of its own
// tag.  A body that gives a root of another tag would leave the claim of its
// own tag with no end.  The deleted twin of the door refuses such a body, and
// gives its reason.

#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

// The tags have a stable identity, so only the body is refused.
namespace neg_singleton_root_body_gives_a_root_of_another_tag_types {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct Other {
    using permission_row = ::foundation::effects::Row<>;
};
// A root of the other tag.  The fixture never links, so the function needs no
// body, and the refusal of the door is the one error.
[[nodiscard]] ::foundation::permissions::ErasedPermission<Other> root_of_other_tag() noexcept;
}  // namespace neg_singleton_root_body_gives_a_root_of_another_tag_types

using namespace neg_singleton_root_body_gives_a_root_of_another_tag_types;

int main() {
    ::foundation::permissions::with_singleton_root<Region>(
        [](::foundation::permissions::ErasedPermission<Region>&&) noexcept { return root_of_other_tag(); });
    return 0;
}
