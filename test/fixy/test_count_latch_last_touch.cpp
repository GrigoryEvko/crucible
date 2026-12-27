// Test of the last touch of fixy/concurrent/CountLatch.h: the step of the last arrival that opens
// the latch is its last touch of the latch.
//
// Why a raw thread
//   Each public door joins its threads inside the scope of the latch, or it refuses a borrow, so no
//   door gives a thread that runs past its latch.  A different door could, such as a pool whose task
//   arrives as its last step.  So the test holds a property of the latch, and not of the doors: a
//   raw thread takes the one arrival, and the program joins it after the latch ended.
//
// Runs
//   With no argument, the thread only arrives.  The mint returns as soon as the count is zero, and
//   the program then writes the stack bytes that the latch had, while the arrival can still run.  A
//   touch of the latch after the step races with that write, and ThreadSanitizer reports it.  With
//   one argument, the thread also reads the latch after that write, in a child process, and the child
//   must end with the exit code of ThreadSanitizer.  So the first run can see such a touch.  A build
//   with no ThreadSanitizer skips the second run.  The steps of the count between that write and that
//   read have relaxed order, so they give the two no order (racing_turns.h).

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/CountLatch.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/Args.h>
#include <fixy/os/Process.h>

#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <thread>
#include <utility>

#include "racing_turns.h"

namespace {

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[arrival-outlives-latch]: a raw thread holds an arrival past the scope of its latch")
// A thread that takes a right and runs past the scope that gave it.
class OutsideThread final {
public:
    template <class Body, class Right>
    void start(Body body, Right right) noexcept {
        thread_ = std::thread{body, std::move(right)};
    }
    void join() noexcept { thread_.join(); }

private:
    std::thread thread_{};
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
using WorkerCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

// The count of the latches of one policy.
constexpr std::uint32_t kLatches = 4000;
// The words of the frame that writes over the frame of a latch.
constexpr std::size_t kFrameWords = 512;
// The exit code of ThreadSanitizer after a report, and the exit code of a test that does not apply.
[[maybe_unused]] constexpr std::uint8_t kRaceExitCode = 66;
[[maybe_unused]] constexpr int kSkipExitCode = 77;

// What the thread does after its arrival.
enum class AfterArrival : std::uint8_t {
    ends,
    reads_the_latch,
};

// Gives the arrival of a latch of one slot to the thread, and waits until the latch is open.  The
// latch lives in the frame of this call, and the thread can still run after it.
template <class Policy>
CRUCIBLE_NOINLINE void open_a_latch_from(OutsideThread& outside, racing_turns::Steps const& written,
                                         AfterArrival after) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const one_slot{1U};
    static_cast<void>(c::mint_count_latch<Policy, 1>(
        ctx, one_slot.view(), [&outside, &written, after](auto& latch, auto arrivals) noexcept {
            auto body = [&latch, &written, after](auto arrival) noexcept {
                static_cast<void>(std::move(arrival).arrive(WorkerCtx{eff::testing::bg()}));
                if (after == AfterArrival::reads_the_latch) {
                    racing_turns::wait_for_steps(written, 1);
                    static_cast<void>(latch.is_open());
                }
            };
            outside.start(body, arrivals.take_last().expect("the one slot has an arrival"));
            std::move(arrivals).expect_empty("the latch has one slot");
        }));
}

// Writes the stack bytes that the frame of the latch had.  Gives one of the words.
CRUCIBLE_NOINLINE std::uint64_t write_the_old_frame(std::uint64_t mark) noexcept {
    ::fixy::FixedArray<std::uint64_t, kFrameWords> words{};
    words.fill(mark);
    return words.at(::foundation::core::index<kFrameWords / 2>());
}

// Opens one latch from a thread that outlives it, writes its old frame, and joins the thread.
template <class Policy>
void outlive_a_latch(std::uint64_t mark, AfterArrival after) noexcept {
    OutsideThread outside{};
    racing_turns::Steps written{0};
    open_a_latch_from<Policy>(outside, written, after);
    CRUCIBLE_TEST_ASSERT(kTest, write_the_old_frame(mark) == mark);
    static_cast<void>(written.fetch_add_relaxed(1));
    outside.join();
}

// The run of a thread that reads the latch after the write of its old frame.
[[nodiscard]] int run_the_planted_read() noexcept {
#if defined(__SANITIZE_THREAD__)
    auto planted_read = []() noexcept { outlive_a_latch<c::Spin>(1, AfterArrival::reads_the_latch); };
    ::fixy::process::Child child = ::fixy::process::spawn_child(kTest, planted_read).expect("the test starts a child");
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(std::move(child)).expect("the test collects the child");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(kRaceExitCode));
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::find(report.output(), "write_the_old_frame").is_some());
    ::fixy::check::pass(kTest, "  ThreadSanitizer sees a read of the latch after the step that opens it\n");
    return 0;
#else
    return kSkipExitCode;
#endif
}

}  // namespace

int main() {
    if (::fixy::os::args().get(1).is_some()) return run_the_planted_read();
    for (std::uint32_t turn = 0; turn < kLatches; ++turn) {
        outlive_a_latch<c::Spin>(turn, AfterArrival::ends);
        outlive_a_latch<c::SpinThenPark<100000>>(turn, AfterArrival::ends);
        outlive_a_latch<c::SpinThenPark<0>>(turn, AfterArrival::ends);
    }
    ::fixy::check::pass(kTest, "  no arrival touches its latch after the step that opens it\n");
    return 0;
}
