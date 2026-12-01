// Negative compile test.  This file must fail to compile.
//
// trace_within calls its visit for each stop of the traced child with no
// consume, so a token that the visit holds by value would end with the visit
// after the run, where no rule reads it.  The linear twin of the trace
// refuses the visit with its reason at the call (LinearBody of
// foundation/core/DoorGates.h).

#include <fixy/Ctx.h>
#include <fixy/os/Process.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Spent {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    auto started = ::fixy::process::spawn_traced_child(test, ::fixy::process::TracedMemory{}, []() noexcept {});
    static_cast<void>(::fixy::process::trace_within(
        std::move(started).expect("the host traces the child"), ::fixy::process::WaitLimit{60000},
        [held = std::move(spent)](::fixy::process::SyscallStop const&) noexcept {}));
    return 0;
}
