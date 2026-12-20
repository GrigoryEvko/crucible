// A ProgramChild keeps the clock keys of the wait with a limit, and
// start_program mints them from its context.  A clock read lifts Nondet, so a
// context without Nondet is refused at the requires-clause of the door.

#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>

namespace eff = foundation::effects;
namespace fp = fixy::process;

namespace {
// Admits IO and Block but not Nondet.
using NoClockCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    NoClockCtx ctx{eff::testing::test()};
    fixy::TestRunnerCtx const runner{eff::testing::test()};
    foundation::os::RootSet const set = fixy::fs::mint_test_root_set(runner, fixy::fs::RootPlan{});
    constexpr foundation::core::TextView program{"/usr/bin/true"};
    fp::ProgramPath const path = fixy::sanitize_absolute_path(fixy::mint_tagged<fixy::tags::source::External>(program))
                                     .expect("the path is a sanitized path");
    [[maybe_unused]] auto started =
        fp::start_program(ctx, set.ref(), path, fp::ProgramArguments{}, fp::ProgramEnvironment{});
    return 0;
}
