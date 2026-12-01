// Negative compile test.  This file must fail to compile.
//
// check_and_run runs its body only when the flag holds a signal, and no check
// consumes the body.  A token that the body holds by value would end with
// the body after the check, where no rule reads it.  The linear twin of the
// check refuses the body with its reason at the call (LinearBody of
// foundation/core/DoorGates.h).

#include <fixy/handle/OneShotFlag.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Spent {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    ::fixy::handle::OneShotFlag flag;
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    static_cast<void>(flag.check_and_run([held = std::move(spent)]() noexcept {}));
    return 0;
}
