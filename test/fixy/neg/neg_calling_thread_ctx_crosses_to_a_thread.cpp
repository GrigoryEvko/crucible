// A context of calling_thread stays on the thread that holds it.
//
// Violation: the test erases the brand of a context of the main thread, and
// gives the context of calling_thread that it gets to a body of run_joined.
// The thread of the body would then hold the context of calling_thread of
// another thread, and read it as its own.
//
// Expected diagnostic: the bare background source is not Sendable, so the
// door refuses the capture of the body.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>

#include <utility>

namespace eff = foundation::effects;

int main() {
    fixy::TestRunnerCtx const test{eff::testing::test()};
    fixy::BgLoadCtx const bg{eff::testing::bg()};
    auto const main_bg = fixy::check::on_main_thread(test, bg);
    fixy::BgLoadCtx const erased = eff::erase_thread(main_bg);
    auto body = [erased]() noexcept { static_cast<void>(erased); };
    static_cast<void>(fixy::thread::run_joined(main_bg, fixy::thread::ThreadOptions{}, std::move(body)));
    return 0;
}
