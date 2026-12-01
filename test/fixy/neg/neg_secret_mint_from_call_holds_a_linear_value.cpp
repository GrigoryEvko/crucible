// A call of mint_secret_from_call that holds a token by value.
//
// The mint calls the call one time, and a call is no consume, so the token
// would end with the call after it, where no rule reads it.  A linear payload
// is built in the call, as mint_linear does.  The linear twin of the mint
// refuses the call with its reason at the call (LinearBody of
// foundation/core/DoorGates.h).

#include <fixy/Secret.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Spent {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    auto const key = ::fixy::mint_secret_from_call([held = std::move(spent)]() noexcept { return 7; });
    static_cast<void>(key);
    return 0;
}
