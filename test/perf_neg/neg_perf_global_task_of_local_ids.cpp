// Negative-compile test.  This file must fail to compile.
//
// The ids of getpid and gettid are ids in the pid namespace of the process.  A cast
// can put them into the types of the global ids, but it makes no GlobalTask.  The
// constructor is private, and only the door that runs the program of the kernel
// reaches it.

#include <crucible/perf/detail/GlobalTask.h>
#include <fixy/Ctx.h>
#include <fixy/os/Process.h>

#include <utility>

int main() {
    ::fixy::InitLoadCtx const ctx{::foundation::effects::testing::init()};
    crucible::perf::detail::CallerIds const ids{
        .process = crucible::perf::GlobalProcessId{std::to_underlying(::fixy::process::current_process(ctx))},
        .thread = crucible::perf::GlobalThreadId{std::to_underlying(::fixy::process::current_thread(ctx))}};
    [[maybe_unused]] crucible::perf::detail::GlobalTask const task{ids};
    return 0;
}
