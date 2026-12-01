// A callable of derive() that holds a token by value.
//
// derive() calls the callable one time, and a call is no consume, so the
// token would end with the callable after the call, where no rule reads it.
// The linear twin of derive refuses the callable with its reason (LinearBody
// of foundation/core/DoorGates.h).  The callable keeps each other rule of
// derive, so the linear reason is the only refusal.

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
    auto const key = ::fixy::mint_secret<int>(1);
    [[maybe_unused]] auto derived =
        key.derive([held = std::move(spent)](int const& value) noexcept { return value + 1; });
    return 0;
}
