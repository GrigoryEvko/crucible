// The context of one thread gives no bare source to another thread.
//
// Violation: the test reads the thread source of a context of the brand
// main_thread, takes the bare background source out of it, and gives that
// source to a body of run_joined.  The thread of the body then holds a
// background source with no brand.
//
// Expected diagnostic: the thread source is no background source and has no
// conversion to one, so the cast from the thread source fails.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>

namespace eff = foundation::effects;

int main() {
    fixy::TestRunnerCtx const test{eff::testing::test()};
    fixy::BgLoadCtx const bg{eff::testing::bg()};
    auto const main_bg = fixy::check::on_main_thread(test, bg);
    auto body = [source = static_cast<eff::Bg const&>(main_bg.cap())]() noexcept { static_cast<void>(source); };
    static_cast<void>(fixy::thread::run_joined(main_bg, fixy::thread::ThreadOptions{}, std::move(body)));
    return 0;
}
