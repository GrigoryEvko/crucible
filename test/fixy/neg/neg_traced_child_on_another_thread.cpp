// Negative compile test.  This file must fail to compile.
//
// The kernel takes the requests of a tracer only from the thread that started
// the child, so each wait of another thread fails.  A TracedChild states
// thread_bound{} (the traced child of fixy/os/Process.h), and run_joined
// refuses a body that takes one to its thread.
//
// Expected diagnostic: the verdict of the door names the capture and the cause.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>

#include <utility>

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    auto do_nothing = []() noexcept {};
    ::fixy::process::TracedChild traced =
        ::fixy::process::spawn_traced_child(test, ::fixy::process::TracedMemory::sealed, do_nothing)
            .expect("the host lets the test trace its child");
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto body = [traced = std::move(traced)]() noexcept { static_cast<void>(traced.id()); };
    [[maybe_unused]] auto started = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body));
    return 0;
}
