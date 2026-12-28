// Negative-compile test.  This file must fail to compile.
//
// getpid gives the id of the process in its own pid namespace, and the programs of
// a load compare global ids.  In a container the two differ, so a load with the id
// of getpid would count a different process.  The options of a load take only the
// task that the door of the global ids gives.

#include <crucible/perf/detail/BpfLoad.h>
#include <fixy/Ctx.h>
#include <fixy/os/Process.h>

int main() {
    ::fixy::InitLoadCtx const ctx{::foundation::effects::testing::init()};
    [[maybe_unused]] crucible::perf::detail::ObjectLoadOptions const options{
        .name = "crucible", .watched = ::fixy::some(::fixy::process::current_process(ctx))};
    return 0;
}
