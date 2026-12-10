// The brand main_thread of foundation/effects/Effect.h names the main thread
// of the process.  The main thread takes it through the two doors that hold
// the key of the brand, and each door ends the process on a second thread.
// Each body that ends the process runs on a thread of run_joined in a child,
// through expect_dies of the Check family, which reads that the test of the
// door ended the child.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

namespace {

namespace eff = ::foundation::effects;
using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;

// The report of a mint of the brand main_thread on a second thread.
constexpr ::foundation::core::TextView kNotTheMainThread{"::fixy::process::is_process_main_thread()"};

// The main thread of the process takes the brand from the two doors.
void the_main_thread_takes_the_brand(TestRunnerCtx const& test) noexcept {
    CRUCIBLE_FATAL_INVARIANT(::fixy::process::is_process_main_thread());
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    auto const main = ::fixy::check::on_main_thread(test, bg);
    static_assert(eff::CtxOfThread<decltype(main), eff::main_thread>);
    auto const init = ::fixy::process::claim_main_init_context();
    static_assert(std::is_same_v<decltype(init), eff::ctx_cap::OnThread<eff::Init, eff::main_thread> const>);
}

// A thread of a thread door is no main thread.
void a_second_thread_is_no_main_thread() noexcept {
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    auto [is_main] = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, []() noexcept {
                         return ::fixy::process::is_process_main_thread();
                     }).expect("the door starts one thread with the default options");
    CRUCIBLE_FATAL_INVARIANT(!is_main);
}

// The test door of the brand ends the process on a second thread.
void the_test_door_ends_a_second_thread(TestRunnerCtx const& test) noexcept {
    expect_dies(
        test,
        [] noexcept {
            ::fixy::BgLoadCtx const bg{eff::testing::bg()};
            static_cast<void>(
                ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [](auto const& thread_ctx) noexcept {
                    TestRunnerCtx const thread_test{eff::testing::test()};
                    static_cast<void>(::fixy::check::on_main_thread(thread_test, thread_ctx));
                }));
        },
        kNotTheMainThread);
}

// The door of the entry of the process ends the process on a second thread.
void the_entry_door_ends_a_second_thread(TestRunnerCtx const& test) noexcept {
    expect_dies(
        test,
        [] noexcept {
            ::fixy::BgLoadCtx const bg{eff::testing::bg()};
            static_cast<void>(::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, []() noexcept {
                static_cast<void>(::fixy::process::claim_main_init_context());
            }));
        },
        kNotTheMainThread);
}

}  // namespace

int main() {
    TestRunnerCtx const test{eff::testing::test()};
    the_main_thread_takes_the_brand(test);
    a_second_thread_is_no_main_thread();
    the_test_door_ends_a_second_thread(test);
    the_entry_door_ends_a_second_thread(test);
    return 0;
}
