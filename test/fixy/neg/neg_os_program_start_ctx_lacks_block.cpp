// start_program forks, reads the status pipe of the child, and execs a
// program: each can park the caller.  The row of execve holds Block, so a
// context without Block is refused at the requires-clause of the door.

#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>

namespace eff = foundation::effects;
namespace fp = fixy::process;

namespace {
// Admits IO and Nondet but not Block.
using NoBlockCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Nondet>>;
}  // namespace

int main() {
    NoBlockCtx ctx{eff::testing::test()};
    fixy::TestRunnerCtx const runner{eff::testing::test()};
    foundation::os::RootSet const set = fixy::fs::mint_test_root_set(runner, fixy::fs::RootPlan{});
    constexpr foundation::core::TextView program{"/usr/bin/true"};
    fp::ProgramPath const path = fixy::sanitize_absolute_path(fixy::mint_tagged<fixy::tags::source::External>(program))
                                     .expect("the path is a sanitized path");
    [[maybe_unused]] auto started =
        fp::start_program(ctx, set.ref(), path, fp::ProgramArguments{}, fp::ProgramEnvironment{});
    return 0;
}
