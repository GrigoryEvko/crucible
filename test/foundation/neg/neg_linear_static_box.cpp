// A static local Box of a token.  A Box of a linear payload is linear, and
// the static has no frame, so no path consumes the token.  The kind
// static-linear of the rule must-consume refuses the object, also in a base
// file.  In this quarantined file, the kind loan-key-static of the rule
// process-wide-state refuses it too, because a Box is an owner of the base
// with an end.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {

struct BoxTag {
    using permission_row = ::foundation::effects::Row<>;
};

}  // namespace

int main() {
    auto token = ::foundation::permissions::mint_permission_root<BoxTag>();
    static auto boxed =
        ::foundation::core::mint_box<decltype(token)>(::foundation::effects::testing::test().alloc, std::move(token));
    static_cast<void>(boxed);
    return 0;
}
