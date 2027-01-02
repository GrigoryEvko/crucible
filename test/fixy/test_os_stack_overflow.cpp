// A stack overflow on a thread of each start form of the base reaches the handler of the fatal
// signals, which runs on the alternate stack of that thread (the alternate stack of
// fixy/os/Signal.h).
//
// Each case runs in a child of the child door.  The child installs the handlers, starts a
// thread in one form, and that thread calls itself up to the guard of its stack.  The handler
// ends the child with a code of its own.  Without an alternate stack the kernel cannot write
// the frame of the signal, and the child ends by the signal.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/Stage.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/ParkedThreads.h>
#include <fixy/os/Process.h>
#include <fixy/os/Signal.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../bounded_wait.h"

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::fixy::thread::ThreadOptions;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
[[nodiscard]] constexpr ::fixy::ColdInitCtx grant_startup() noexcept {
    return ::fixy::ColdInitCtx{eff::testing::init()};
}
using WorkerCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
[[nodiscard]] constexpr WorkerCtx grant_worker() noexcept { return WorkerCtx{eff::testing::bg()}; }
using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// The longest wait for a child.
constexpr ::fixy::process::WaitLimit kChildLimit{30000};

// The code of a child whose handler ran, and the one of a child whose thread came back.
constexpr std::uint8_t kHandlerRan = 42;
constexpr std::uint8_t kNoOverflow = 1;

// The report of the handlers.  It ends the child for a fault of memory only.
void end_from_handler(int signal_number) noexcept {
    bool const is_fault = signal_number == ::fixy::signal::number_of(::fixy::signal::FatalSignal::segmentation_fault);
    ::fixy::process::exit_now(kTest, is_fault ? kHandlerRan : kNoOverflow);
}

// Uses the stack of the calling thread up to its guard, one KiB in each call.  Each call reads the
// frame of its caller, so the compiler cannot turn the recursion into a loop.  The depth never
// gets to the limit, which prevents a warning about a recursion with no end.
using Frame = ::fixy::FixedArray<std::uint64_t, 128>;
constinit ::fixy::Atomic<std::uint64_t> overflow_limit{~std::uint64_t{0}};
[[gnu::noinline]] std::uint64_t overflow_stack(std::uint64_t depth, Frame const& caller) noexcept {
    ::fixy::Index<128> const place = ::fixy::Index<128>::check(depth % 128).expect("a word of the frame");
    Frame kept{};
    kept.set(place, depth ^ caller.at(place));
    if (depth == overflow_limit.load_acquire()) return 0;
    return overflow_stack(depth + 1, kept) + kept.at(place);
}
void overflow_this_thread() noexcept {
    static_cast<void>(overflow_stack(0, Frame{}));
    ::fixy::process::exit_now(kTest, kNoOverflow);
}

// Runs start in a child with the handlers of the base.  The child must end in the handler.
template <class Start>
void expect_the_handler(::fixy::TextView form, Start start) noexcept {
    ::fixy::process::ChildReport const report =
        ::fixy::process::spawn_child(kTest,
                                     [start]() noexcept {
                                         ::fixy::signal::install_fatal_handlers(grant_startup(), &end_from_handler)
                                             .expect("the child installs its handlers");
                                         start();
                                         ::fixy::process::exit_now(kTest, kNoOverflow);
                                     })
            .and_then([](::fixy::process::Child child) noexcept {
                return ::fixy::process::wait_within(std::move(child), kChildLimit);
            })
            .expect("the child door starts and collects a child");
    if (!report.is_exit_with(kHandlerRan)) {
        bool const is_fault =
            report.is_signaled_by(::fixy::signal::number_of(::fixy::signal::FatalSignal::segmentation_fault));
        ::fixy::report(::fixy::Sink::Err, "the child of {} ended {}, and it wrote:\n{}\n", form,
                       is_fault ? ::fixy::TextView{"by the fault"} : ::fixy::TextView{"in a different way"},
                       report.output());
    }
    CRUCIBLE_TEST_ASSERT(kTest, !report.is_ended_at_limit());
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(kHandlerRan));
    ::fixy::check::pass(kTest, "  an overflow on {} reaches the handler\n", form);
}

// Each form starts no thread that ends before the overflow.  ThreadSanitizer reports such a thread
// at the end of the child, and the report changes the exit code.
void overflow_in_a_joined_body() noexcept {
    static_cast<void>(
        ::fixy::thread::run_joined(grant_worker(), ThreadOptions{}, []() noexcept { overflow_this_thread(); }));
}

void overflow_beside_a_continuation() noexcept {
    static_cast<void>(::fixy::thread::run_beside(
        grant_worker(), ThreadOptions{}, []() noexcept { overflow_this_thread(); }, []() noexcept {}));
}

// The smallest stack that the C library takes for a thread is far less than the preset.
void overflow_on_a_small_stack() noexcept {
    ThreadOptions const small{.stack_bytes = std::size_t{128} << 10U};
    static_cast<void>(::fixy::thread::run_joined(grant_worker(), small, []() noexcept { overflow_this_thread(); }));
}

void overflow_on_a_parked_thread() noexcept {
    auto threads = ::fixy::thread::mint_parked_threads<1>(grant_worker(), ThreadOptions{});
    static_cast<void>(::fixy::thread::run_joined(grant_worker(), threads, []() noexcept {}));
    static_cast<void>(::fixy::thread::run_joined(grant_worker(), threads, []() noexcept { overflow_this_thread(); }));
}

void overflow_on_an_owned_thread() noexcept {
    auto thread = ::fixy::thread::mint_owned_thread(grant_worker(), ThreadOptions{}, [] noexcept {
                      overflow_this_thread();
                  }).expect("the child starts its thread");
    std::move(thread).join();
}

// Waits while a different thread of the child overflows its stack, which ends the child.
constinit ::fixy::Atomic<std::uint32_t> never_set{0};
void wait_for_the_overflow() noexcept {
    bounded_wait::wait_for("the overflow on a different thread", [] { return never_set.load_acquire() != 0; });
}

// The caller runs the near half and never ends it, so the one seat takes the far half.
void overflow_on_a_seat_of_a_pool() noexcept {
    using Host = cc::PoolHost<1, 1>;
    using Worker = Host::Worker;
    PoolCtx const ctx{eff::testing::bg()};
    ::fixy::Box<Host> const host =
        cc::mint_pool_host<1, 1>(ctx, ThreadOptions{}, cc::WorkerPlan<1>::flat(cc::WorkerCount{1}))
            .expect("the child starts the seat of its host");
    static_cast<void>(host->run(ctx, [](Worker& worker) noexcept {
        auto const [near, far] = worker.join(
            [](Worker&) noexcept {
                wait_for_the_overflow();
                return 0;
            },
            [](Worker&) noexcept {
                overflow_this_thread();
                return 0;
            });
        return near + far;
    }));
}

// The two stages of a pipeline over channels that hold nothing.
struct EmptyChannel {};
struct Consumer {
    using channel_type = EmptyChannel;
    static constexpr std::size_t per_call_working_set = 64;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] ::fixy::Option<std::uint64_t> try_pop() noexcept { return ::fixy::none; }
};
struct Producer {
    using channel_type = EmptyChannel;
    static constexpr std::size_t per_call_working_set = 64;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] bool try_push(std::uint64_t const&) noexcept { return true; }
};
constexpr cc::keeps_cpus_of_starter kForegroundStage{"a foreground stage of this test sets no mask"};
[[= kForegroundStage]] void overflowing_stage(Consumer&&, Producer&&) noexcept { overflow_this_thread(); }
[[= kForegroundStage]] void waiting_stage(Consumer&&, Producer&&) noexcept { wait_for_the_overflow(); }

void overflow_in_a_stage() noexcept {
    ::fixy::HotFgCtx ctx = eff::testing::foreground();
    ::fixy::BgDrainCtx const coordinator{eff::testing::bg()};
    auto pipeline = cc::mint_pipeline(coordinator, cc::mint_stage<&overflowing_stage>(ctx, Consumer{}, Producer{}),
                                      cc::mint_stage<&waiting_stage>(ctx, Consumer{}, Producer{}));
    static_cast<void>(std::move(pipeline).run(coordinator));
}

}  // namespace

int main() {
    expect_the_handler("the thread that installed the handlers", &overflow_this_thread);
    expect_the_handler("a thread of run_joined", &overflow_in_a_joined_body);
    expect_the_handler("a thread of run_beside", &overflow_beside_a_continuation);
    expect_the_handler("a thread with a small stack", &overflow_on_a_small_stack);
    expect_the_handler("a parked thread", &overflow_on_a_parked_thread);
    expect_the_handler("an owned thread", &overflow_on_an_owned_thread);
    expect_the_handler("a seat of a pool", &overflow_on_a_seat_of_a_pool);
    expect_the_handler("a stage of a pipeline", &overflow_in_a_stage);
    ::fixy::check::pass(kTest, "test_os_stack_overflow: all tests passed\n");
    return 0;
}
