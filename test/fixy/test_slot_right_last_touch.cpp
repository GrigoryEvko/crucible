// Test of the last touch of fixy/concurrent/CountLatch.h, of fixy/concurrent/Phaser.h and of
// fixy/concurrent/Completion.h.  The step of the last arrival that opens a latch is its last touch of
// the latch.  No party touches a phaser after has_ended gave true.  The exchange of a filler is its
// last touch of the cell.
//
// Why a raw thread
//   Each public door joins its threads inside the scope of the object, or it refuses a borrow, so no
//   door gives a thread that runs past its object.  A different door could, such as a pool whose task
//   arrives as its last step.  So the test holds a property of the object, and not of the doors: a
//   raw thread takes one right, and the program joins it after the object ended.
//
// Phaser
//   The raw thread leaves in the first phase.  The calling thread waits for that phase, leaves in the
//   next one, waits until the phaser has ended, and ends the scope.  The calling thread most often
//   arrives first, because the start of the raw thread takes longer.  So the raw thread completes the
//   phase, and it writes the release words while the calling thread goes on.  With one shard, both
//   parties share it.  With two shards, the last release word is that of an empty shard.
//
// Body of the scope
//   A raw thread also reads a value of the body of a latch after the body returned, and only then it
//   arrives.  A body with no linear value lives until the latch opened, so the value is still there.
//
// Runs
//   With no argument, the thread only ends its right.  The mint returns as soon as the other side can
//   go on, and the program then writes the stack bytes that the object had, while the raw thread can
//   still run.  A touch of the object after the last step races with that write, and ThreadSanitizer
//   reports it.  With one argument, the thread also reads the object after that write, in a child
//   process for each object, and the child must end with the exit code of ThreadSanitizer.  So the
//   first run can see such a touch.  A build with no ThreadSanitizer skips the second run.  The steps
//   of the count between that write and that read have relaxed order, so they give the two no order
//   (racing_turns.h).

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/CountLatch.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/Phaser.h>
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

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[arrival-outlives-latch]: a raw thread holds a right past the scope of its object")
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

// A spin of 10 milliseconds, so a wait for a thread that has a core sees the last
// step with no park.
using c::operator""_us;
using LongSpin = c::SpinFor<10000_us>;

// The words of the frame that writes over the frame of an object.
constexpr std::size_t kFrameWords = 512;
// The exit code of ThreadSanitizer after a report, and the exit code of a test that does not apply.
[[maybe_unused]] constexpr std::uint8_t kRaceExitCode = 66;
[[maybe_unused]] constexpr int kSkipExitCode = 77;

// The object that the raw thread outlives.
enum class Scene : std::uint8_t {
    latch,
    phaser_of_one_shard,
    phaser_of_two_shards,
    request,
};

// The count of the objects of a scene for one policy.  ThreadSanitizer reports a planted read after the last step of a
// latch or of a request at one of the first four objects.  A phaser needs up to 1,500, because the read must come
// beside the end of the scope.  AddressSanitizer reports some of these reads when the frame ended, and each other build
// sees only a late write.  So the builds with no ThreadSanitizer take few objects.
[[nodiscard]] constexpr std::uint32_t count_objects_of([[maybe_unused]] Scene scene) noexcept {
#if defined(__SANITIZE_THREAD__)
    return scene == Scene::latch || scene == Scene::request ? 64 : 2000;
#else
    return 200;
#endif
}

// What the thread does after the end of its right.
enum class AfterRight : std::uint8_t {
    ends,
    reads_the_object,
};

// Gives the arrival of a latch of one slot to the thread, and waits until the latch is open.  The
// latch lives in the frame of this call, and the thread can still run after it.
template <class Policy>
CRUCIBLE_NOINLINE void open_a_latch_from(OutsideThread& outside, racing_turns::Steps const& written,
                                         AfterRight after) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const one_slot{1U};
    static_cast<void>(c::mint_count_latch<Policy, 1>(
        ctx, one_slot.view(), [&outside, &written, after](auto& latch, auto arrivals) noexcept {
            auto body = [&latch, &written, after](auto arrival) noexcept {
                static_cast<void>(std::move(arrival).arrive(WorkerCtx{eff::testing::bg()}));
                if (after == AfterRight::reads_the_object) {
                    racing_turns::wait_for_steps(written, 1);
                    static_cast<void>(latch.is_open());
                }
            };
            outside.start(body, arrivals.take_last().expect("the one slot has an arrival"));
            std::move(arrivals).expect_empty("the latch has one slot");
        }));
}

// Gives the seat of the second party of a phaser to the thread, which leaves in the first phase.  The
// first party waits for that phase, leaves in the next one, and waits until the phaser has ended.  The
// phaser lives in the frame of this call, and the thread can still run after it.
template <class Policy, std::size_t Shards>
CRUCIBLE_NOINLINE void leave_a_phaser_from(OutsideThread& outside, racing_turns::Steps const& written,
                                           AfterRight after) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, Shards> shard_sizes{};
    shard_sizes.fill(2 / Shards);
    static_cast<void>(c::mint_phaser<Policy, 2>(
        shard_sizes.view(), [&ctx, &outside, &written, after](auto& phaser, auto seats) noexcept {
            auto body = [&phaser, &written, after](auto seat) noexcept {
                static_cast<void>(std::move(seat).arrive_and_leave(WorkerCtx{eff::testing::bg()}));
                if (after == AfterRight::reads_the_object) {
                    racing_turns::wait_for_steps(written, 1);
                    static_cast<void>(phaser.has_ended());
                }
            };
            outside.start(body, seats.take_last().expect("the second party has a seat"));
            auto seat = seats.take_last().expect("the first party has a seat");
            seat.arrive_and_wait(ctx);
            static_cast<void>(std::move(seat).arrive_and_leave(ctx));
            while (!phaser.has_ended())
                CRUCIBLE_SPIN_PAUSE;
            std::move(seats).expect_empty("the phaser has two first parties");
        }));
}

// Gives the filler of a request to the thread, and waits for the end of the request.  The cell lives in
// the frame of this call, and the thread can still run after it.
template <class Policy>
CRUCIBLE_NOINLINE void end_a_request_from(OutsideThread& outside, racing_turns::Steps const& written,
                                          AfterRight after) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(
        c::mint_completion<Policy, std::uint32_t>([&ctx, &outside, &written, after](auto& cell, auto source) noexcept {
            auto [completion, filler] = std::move(source).hold(::fixy::Unit{});
            auto body = [&cell, &written, after](auto own_filler) noexcept {
                static_cast<void>(std::move(own_filler).fill(WorkerCtx{eff::testing::bg()}, 1U));
                if (after == AfterRight::reads_the_object) {
                    racing_turns::wait_for_steps(written, 1);
                    static_cast<void>(cell.is_full());
                }
            };
            outside.start(body, std::move(filler));
            static_cast<void>(std::move(completion).wait(ctx));
        }));
}

// Writes the stack bytes that the frame of the object had.  Gives one of the words.
CRUCIBLE_NOINLINE std::uint64_t write_the_old_frame(std::uint64_t mark) noexcept {
    ::fixy::FixedArray<std::uint64_t, kFrameWords> words{};
    words.fill(mark);
    return words.at(::foundation::core::index<kFrameWords / 2>());
}

// Ends the right of one object from a thread that outlives it, writes its old frame, and joins the
// thread.
template <Scene Object, class Policy>
void outlive_an_object(std::uint64_t mark, AfterRight after) noexcept {
    OutsideThread outside{};
    racing_turns::Steps written{0};
    if constexpr (Object == Scene::latch) {
        open_a_latch_from<Policy>(outside, written, after);
    } else if constexpr (Object == Scene::request) {
        end_a_request_from<Policy>(outside, written, after);
    } else {
        leave_a_phaser_from<Policy, Object == Scene::phaser_of_one_shard ? 1 : 2>(outside, written, after);
    }
    CRUCIBLE_TEST_ASSERT(kTest, write_the_old_frame(mark) == mark);
    static_cast<void>(written.fetch_add_relaxed(1));
    outside.join();
}

// A value of a body.  Its end takes the mark back, so a later read does not find it.
class BodyMark final {
public:
    BodyMark() noexcept = default;
    BodyMark(BodyMark&&) noexcept {}
    BodyMark(BodyMark const&) = delete("one body holds the mark");
    BodyMark& operator=(BodyMark const&) = delete("one body holds the mark");
    BodyMark& operator=(BodyMark&&) = delete("one body holds the mark");
    ~BodyMark() { is_here_.store_release(false); }

    [[nodiscard]] bool is_here() const noexcept { return is_here_.load_acquire(); }

private:
    ::fixy::Atomic<bool> is_here_{true};
};

// The thread reads a value of the body for kLateReads turns after the body returned, and then it
// arrives.  The body holds no linear value, so it lives until the latch opened (the body of a scope
// of fixy/concurrent/SlotScope.h).
void read_a_body_after_its_return() noexcept {
    constexpr std::uint32_t kLateReads = 100000;
    WorkerCtx const ctx{eff::testing::bg()};
    ::fixy::FixedArray<std::uint32_t, 1> const one_slot{1U};
    OutsideThread outside{};
    racing_turns::Steps returned{0};
    static_cast<void>(c::mint_count_latch<LongSpin, 1>(
        ctx, one_slot.view(), [mark = BodyMark{}, &outside, &returned](auto& /*latch*/, auto arrivals) noexcept {
            auto read_late = [&mark, &returned](auto arrival) noexcept {
                racing_turns::wait_for_steps(returned, 1);
                for (std::uint32_t turn = 0; turn < kLateReads; ++turn)
                    CRUCIBLE_TEST_ASSERT(kTest, mark.is_here());
                static_cast<void>(std::move(arrival).arrive(WorkerCtx{eff::testing::bg()}));
            };
            outside.start(read_late, arrivals.take_last().expect("the one slot has an arrival"));
            std::move(arrivals).expect_empty("the latch has one slot");
            static_cast<void>(returned.fetch_add_relaxed(1));
        }));
    outside.join();
}

// The thread keeps the completion of a request that ended, and the body returns.  The thread would
// read the cell after its end, so the mint ends the process.  Nobody makes the step that the thread
// waits for.
void keep_a_completion_past_its_cell() noexcept {
    OutsideThread outside{};
    racing_turns::Steps never{0};
    static_cast<void>(
        c::mint_completion<LongSpin, std::uint32_t>([&outside, &never](auto& /*cell*/, auto source) noexcept {
            auto [completion, filler] = std::move(source).hold(::fixy::Unit{});
            auto keep = [&never](auto kept) noexcept {
                racing_turns::wait_for_steps(never, 1);
                static_cast<void>(std::move(kept).wait(WorkerCtx{eff::testing::bg()}));
            };
            outside.start(keep, std::move(completion));
            static_cast<void>(std::move(filler).fill(WorkerCtx{eff::testing::bg()}, 1U));
        }));
    outside.join();
}

// The three policies of one scene, for the same count of objects each.
template <Scene Object>
void outlive_each_object() noexcept {
    for (std::uint32_t turn = 0; turn < count_objects_of(Object); ++turn) {
        outlive_an_object<Object, LongSpin>(turn, AfterRight::ends);
        outlive_an_object<Object, c::SpinFor<100_us>>(turn, AfterRight::ends);
        outlive_an_object<Object, c::SpinFor<0_us>>(turn, AfterRight::ends);
    }
}

#if defined(__SANITIZE_THREAD__)
// The run of a thread that reads the object after the write of its old frame, in a child process.
template <Scene Object>
void see_the_planted_read() noexcept {
    auto planted_read = []() noexcept { outlive_an_object<Object, LongSpin>(1, AfterRight::reads_the_object); };
    ::fixy::process::Child child = ::fixy::process::spawn_child(kTest, planted_read).expect("the test starts a child");
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(std::move(child)).expect("the test collects the child");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(kRaceExitCode));
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::find(report.output(), "write_the_old_frame").is_some());
}
#endif

// The planted read of each scene.
[[nodiscard]] int run_the_planted_reads() noexcept {
#if defined(__SANITIZE_THREAD__)
    see_the_planted_read<Scene::latch>();
    see_the_planted_read<Scene::phaser_of_one_shard>();
    see_the_planted_read<Scene::phaser_of_two_shards>();
    see_the_planted_read<Scene::request>();
    ::fixy::check::pass(kTest, "  ThreadSanitizer sees a read of each object after the last step of a right\n");
    return 0;
#else
    return kSkipExitCode;
#endif
}

}  // namespace

int main() {
    if (::fixy::os::args().get(1).is_some()) return run_the_planted_reads();
    outlive_each_object<Scene::latch>();
    outlive_each_object<Scene::phaser_of_one_shard>();
    outlive_each_object<Scene::phaser_of_two_shards>();
    outlive_each_object<Scene::request>();
    read_a_body_after_its_return();
    ::fixy::check::expect_dies(kTest, keep_a_completion_past_its_cell,
                               "fatal invariant failed: cell.has_no_open_request()");
    ::fixy::check::pass(kTest, "  no arrival touches an open latch, no party a phaser that has ended, and no filler a "
                               "cell that is full\n");
    return 0;
}
