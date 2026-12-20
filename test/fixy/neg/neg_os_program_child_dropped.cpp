// A ProgramChild names a program that runs, and only wait_program,
// wait_program_within and stop_program end it.  A start whose child no door
// ends leaves the program with no wait, and the rule must-consume refuses it.

#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>

namespace eff = foundation::effects;
namespace fp = fixy::process;

namespace {
// Admits IO, Block and Nondet: the row of the start and of its clock wait.
using ProgramCtx =
    eff::Ctx<eff::Test,
             eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
}  // namespace

int main() {
    ProgramCtx ctx{eff::testing::test()};
    foundation::os::RootSet const set = fixy::fs::mint_test_root_set(ctx, fixy::fs::RootPlan{});
    constexpr foundation::core::TextView program{"/usr/bin/true"};
    fp::ProgramPath const path = fixy::sanitize_absolute_path(fixy::mint_tagged<fixy::tags::source::External>(program))
                                     .expect("the path is a sanitized path");
    auto started = fp::start_program(ctx, set.ref(), path, fp::ProgramArguments{}, fp::ProgramEnvironment{});
    return started.is_ok() ? 0 : 1;
}
