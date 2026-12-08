// Negative compile test.  This file must fail to compile.
//
// A stop of a system call gives its exit only to the exit arm of its match,
// and an exit has no number: the kernel gives the number and the arguments
// only at the entry.  So a read of the number at an exit does not compile.

#include <fixy/Ctx.h>
#include <fixy/os/Process.h>

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto started = ::fixy::process::spawn_traced_child(test, ::fixy::process::TracedMemory{}, []() noexcept {});
    static_cast<void>(::fixy::process::trace_within(
        std::move(started).expect("the host traces the child"), ::fixy::process::WaitLimit{60000},
        [](::fixy::process::SyscallStop const& stop) noexcept {
            stop.match([](::fixy::process::SyscallEntry const&) noexcept {},
                       [](::fixy::process::SyscallExit const& exit) noexcept { static_cast<void>(exit.number()); });
        }));
    return 0;
}
