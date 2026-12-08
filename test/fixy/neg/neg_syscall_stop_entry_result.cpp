// Negative compile test.  This file must fail to compile.
//
// A stop of a system call gives its entry only to the entry arm of its
// match, and an entry has no result: the kernel gives the word that the call
// gives back only at the exit.  So a read of the result at an entry does not
// compile.

#include <fixy/Ctx.h>
#include <fixy/os/Process.h>

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto started = ::fixy::process::spawn_traced_child(test, ::fixy::process::TracedMemory{}, []() noexcept {});
    static_cast<void>(::fixy::process::trace_within(
        std::move(started).expect("the host traces the child"), ::fixy::process::WaitLimit{60000},
        [](::fixy::process::SyscallStop const& stop) noexcept {
            stop.match([](::fixy::process::SyscallEntry const& entry) noexcept { static_cast<void>(entry.result()); },
                       [](::fixy::process::SyscallExit const&) noexcept {});
        }));
    return 0;
}
