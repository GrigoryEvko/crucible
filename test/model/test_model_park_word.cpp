// No wake of a park at a position is lost, in each execution of some small
// programs (fixy/concurrent/ParkWord.h, foundation/os/WakeWord.h).
//
// A producer publishes the items of a stream, and a consumer parks until the
// stream reaches a position.  A consumer that sleeps for ever leaves no thread
// with a step, and that is a failure of the search.  Each item is plain data, so
// a head that gives no order with its item is a race.  Each program also reads
// the count of the futex wakes: a park that a notifier ended paid one wake, and
// each other park paid none.
//
// The drain of the trace ring parks in this way (src/BackgroundThread.cpp).  The
// consumer of the last two programs has the steps of its loop: DrainTraceRingFn
// reads the calls, pops, and parks for a full batch or for one item.  The publish
// stage parks for a message or an owner job, with no position (run_stage).
//
// The fence is the fenced kind of fixy/concurrent/AsymmetricFence.h.  The
// expedited kind runs a barrier of the kernel, which the checker does not have.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/AsymmetricFence.h>
#include <fixy/concurrent/ParkWord.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Time.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/WakeWord.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace eff = ::foundation::effects;
namespace core = ::foundation::core;
namespace cc = ::fixy::concurrent;
using cc::ParkEnd;
using ::fixy::futex::Deadline;
using ::foundation::os::WakePosition;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using model::is_large_run;
using model::is_part_run;
using Bound = core::Option<Deadline>;

[[nodiscard]] ::fixy::BgLoadCtx const& context() noexcept {
    static constexpr ::fixy::BgLoadCtx ctx{eff::testing::bg()};
    return ctx;
}

// The notify of a producer after a publish, and its wrong forms.
enum class Notify : std::uint8_t {
    at_its_position,
    with_no_position,  // each publish takes the word, as for a park with no position
    with_no_fence,  // no light side between the publish and the load of the word
    before_the_publish,
    of_any_park,  // the cold wake takes each mark, and not the one that the notifier read
};

// The call of a cause that no publish carries, and its wrong forms.
enum class Call : std::uint8_t {
    store_then_wake,
    wake_then_store,
    store_then_notify_at,  // the position of the stream did not move, so no park ends
};

// The loop of the consumer, and its wrong forms.
enum class Loop : std::uint8_t {
    reads_calls_first,
    reads_calls_last,  // the pop comes before the read of the calls
    parks_with_no_call,  // the test of the park reads the stream alone
};

// A stream of two items, the calls of a consumer, and the word of its park.
struct Stream final {
    core::Atomic<std::uint32_t> head{0};
    core::Atomic<std::uint32_t> calls{0};
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    std::uint32_t cause = 0;
    ::foundation::os::WakeWord word{};
    cc::WordParker parker{cc::mint_park_seed(context(), cc::mint_fenced_fence(context()))};

    // Publishes the item that moves the stream to the position 1 or 2.
    template <Notify Form = Notify::at_its_position>
    void publish(std::uint32_t position) noexcept {
        WakePosition const reached{position};
        (position == 1 ? first : second) = position;
        if constexpr (Form == Notify::before_the_publish) parker.notify_at(word, reached);
        head.store_release(position);
        if constexpr (Form == Notify::at_its_position) parker.notify_at(word, reached);
        if constexpr (Form == Notify::with_no_position) parker.notify(word);
        if constexpr (Form == Notify::with_no_fence) word.wake_if_reached(reached);
        if constexpr (Form == Notify::of_any_park) {
            core::fence_seq_cst();
            if (word.is_parked()) word.wake();
        }
    }

    template <Call Form = Call::store_then_wake>
    void call() noexcept {
        if constexpr (Form == Call::wake_then_store) word.wake();
        cause = 7;
        static_cast<void>(calls.fetch_add_acq_rel(1));
        if constexpr (Form == Call::store_then_wake) word.wake();
        if constexpr (Form == Call::store_then_notify_at) parker.notify_at(word, WakePosition{head.load_acquire()});
    }

    // Parks until the stream reaches the position, a call that the consumer did
    // not take, or the deadline.  An end by a wake has one of these causes.
    template <Loop Form = Loop::reads_calls_first>
    [[nodiscard]] ParkEnd park(model::Run run, std::uint32_t position, Bound deadline,
                               std::uint32_t calls_taken = 0) noexcept {
        auto const is_reached = [this, position]() noexcept { return head.load_acquire() >= position; };
        auto const is_called = [this, calls_taken]() noexcept { return calls.load_acquire() != calls_taken; };
        ParkEnd const end = parker.park_at(context(), word, WakePosition{position}, deadline, [&]() noexcept {
            return is_reached() || (Form != Loop::parks_with_no_call && is_called());
        });
        if (end != ParkEnd::deadline_passed)
            run.require(is_reached() || is_called(), "a park ended before its position");
        return end;
    }
};

// One when a notifier paid a futex wake for the park.
[[nodiscard]] std::uint32_t wakes_of(ParkEnd end) noexcept {
    return end == ParkEnd::woken || end == ParkEnd::raced_a_wake ? 1 : 0;
}

// The consumer parks for a full batch of two items.  The first item pays no wake.
template <Notify Form = Notify::at_its_position>
void run_full_batch(model::Run run) noexcept {
    Stream stream{};
    std::uint32_t paid = 0;
    run.threads(
        [&]() noexcept {
            stream.template publish<Form>(1);
            run.require(stream.word.count_wakes() == 0, "an item before the position pays a wake");
            stream.template publish<Form>(2);
        },
        [&]() noexcept {
            paid = wakes_of(stream.park(run, 2, core::none));
            run.require(stream.first == 1 && stream.second == 2, "the consumer has the batch and not its items");
        });
    run.require(stream.word.count_wakes() == paid, "a park paid a wake that did not end it");
}

// The consumer parks for one item with a deadline, and then for the second item
// with none.  The notifier of the first item can read the mark of the first park and
// come late, when the consumer is in the second one.
template <Notify Form = Notify::at_its_position>
void run_late_notifier(model::Run run, Deadline deadline) noexcept {
    Stream stream{};
    std::uint32_t paid = 0;
    run.threads(
        [&]() noexcept {
            stream.template publish<Form>(1);
            stream.template publish<Form>(2);
        },
        [&]() noexcept {
            paid = wakes_of(stream.park(run, 1, core::some(deadline)));
            paid += wakes_of(stream.park(run, 2, core::none));
            run.require(stream.first == 1 && stream.second == 2, "the consumer has the batch and not its items");
        });
    run.require(stream.word.count_wakes() == paid, "a park paid a wake that did not end it");
}

// The loop of the drain, until it took a call.  It gives the wakes that its parks cost.
template <Loop Form>
[[nodiscard]] std::uint32_t drain_until_a_call(model::Run run, Stream& stream, Bound deadline) noexcept {
    std::uint32_t taken = 0;
    std::uint32_t paid = 0;
    for (;;) {
        std::uint32_t const early = Form == Loop::reads_calls_last ? stream.head.load_acquire() : 0;
        std::uint32_t const called = stream.calls.load_acquire();
        std::uint32_t const reached = Form == Loop::reads_calls_last ? early : stream.head.load_acquire();
        bool const is_idle = reached == taken && called == 0;
        taken = reached;
        if (called != 0) break;
        // An idle drain waits for one item with no deadline, and each other one for a full batch.
        Bound const bound = is_idle ? Bound{core::none} : deadline;
        paid += wakes_of(stream.template park<Form>(run, taken + (is_idle ? 1U : 2U), bound));
    }
    run.require(stream.cause == 7, "the consumer has the call and not its cause");
    run.require(taken >= 1, "a call left an item of its caller in the ring");
    return paid;
}

// The producer publishes one item, which fills no batch, and calls the consumer.  With a
// deadline, the call can come while the consumer goes from a full batch to one item.
template <Call CallForm = Call::store_then_wake, Loop LoopForm = Loop::reads_calls_first>
void run_call(model::Run run, Bound deadline) noexcept {
    Stream stream{};
    std::uint32_t paid = 0;
    run.threads(
        [&]() noexcept {
            stream.publish(1);
            stream.template call<CallForm>();
        },
        [&]() noexcept { paid = drain_until_a_call<LoopForm>(run, stream, deadline); });
    run.require(stream.word.count_wakes() == paid, "a park paid a wake that did not end it");
}

// A stop from a thread that is not the producer races the items and the deadline.
template <std::uint32_t Items>
void run_stop(model::Run run, Bound deadline) noexcept {
    Stream stream{};
    std::uint32_t paid = 0;
    auto produce = [&]() noexcept {
        stream.publish(1);
        if constexpr (Items == 2) stream.publish(2);
    };
    auto stop = [&]() noexcept { stream.call(); };
    // A stop owes the producer nothing, so the loop asks for no item at its end.
    auto consume = [&]() noexcept {
        std::uint32_t taken = 0;
        while (stream.calls.load_acquire() == 0) {
            std::uint32_t const reached = stream.head.load_acquire();
            bool const is_idle = reached == taken;
            taken = reached;
            paid += wakes_of(stream.park(run, taken + (is_idle ? 1U : 2U), is_idle ? Bound{core::none} : deadline));
        }
        run.require(stream.cause == 7, "the consumer has the call and not its cause");
    };
    run.threads(produce, stop, consume);
    run.require(stream.word.count_wakes() == paid, "a park paid a wake that did not end it");
}

// The two causes of work of the publish stage, each with its item (src/BackgroundThread.cpp).  The build
// stage pushes a message, and a different thread posts an owner job.
struct Stage final {
    core::Atomic<std::uint32_t> pushed{0};
    core::Atomic<std::uint32_t> posted{0};
    std::uint32_t message = 0;
    std::uint32_t job = 0;
    ::foundation::os::WakeWord word{};
    // The word of the stage takes the key of the ring and a fence on both sides.
    cc::WordParker parker{cc::mint_park_seed(context(), cc::mint_fenced_fence(context())).with_fenced_sides()};

    // Stores the cause, and notifies the stage after its fence.  The wrong form has no fence.
    template <bool HasFence>
    void notify_after(core::Atomic<std::uint32_t>& cause) noexcept {
        cause.store_release(1);
        if constexpr (HasFence) {
            parker.notify(word);
        } else {
            word.wake_if_parked();
        }
    }
};

// The stage takes the message and the job in any order, and it parks with no deadline while it has neither.
template <bool PushHasFence = true, bool PostHasFence = true>
void run_stage(model::Run run) noexcept {
    Stage stage{};
    run.threads(
        [&]() noexcept {
            stage.message = 3;
            stage.template notify_after<PushHasFence>(stage.pushed);
        },
        [&]() noexcept {
            stage.job = 5;
            stage.template notify_after<PostHasFence>(stage.posted);
        },
        [&]() noexcept {
            std::uint32_t pushes = 0;
            std::uint32_t posts = 0;
            auto const has_work = [&]() noexcept {
                return stage.pushed.load_acquire() != pushes || stage.posted.load_acquire() != posts;
            };
            while (pushes + posts < 2) {
                if (!has_work()) static_cast<void>(stage.parker.park_unless(context(), stage.word, has_work));
                pushes = stage.pushed.load_acquire();
                posts = stage.posted.load_acquire();
            }
            run.require(stage.message == 3 && stage.job == 5, "the stage has the causes and not their items");
        });
}

// One of the programs of two threads.  The check of the orders runs each of them.
void run_each_program(model::Run run, Deadline deadline) noexcept {
    switch (run.pick(4)) {
        case 0:
            return run_full_batch(run);
        case 1:
            return run_late_notifier(run, deadline);
        case 2:
            return run_call(run, core::none);
        default:
            return run_call(run, core::some(deadline));
    }
}

// The orders of WakeWord.h that no program here needs, one at a time.  The fence of
// wake() and the acquire of is_parked are necessary: a weaker one loses a wake, or it
// gives the consumer the end of a park and not the cause.
//
//   wake_if_parked, wake_if_reached, wake_parked_
//                 The notifier runs a seq_cst fence between its cause and the word, and
//                 that fence gives the write of the cold wake its release order.  The
//                 mark carries no data, so the notifier needs no acquire.
//   count_wakes   The producer reads the count of its own wakes.
constexpr ::fixy::TextView kWakeWordQuestions{"wake_if_parked: load acquire: relaxed\n"
                                              "wake_if_reached: load acquire: relaxed\n"
                                              "count_wakes: load acquire: relaxed\n"
                                              "wake_parked_: cas acq_rel: acquire, release, relaxed\n"
                                              "wake_parked_: failed cas acquire: relaxed\n"};

// The orders of ParkWord.h that no program here needs, one at a time.  The two sides of the
// fence are in AsymmetricFence.h, and the programs need each of them as it is.
//
//   mark_parked_  The heavy side of the fence follows the mark.
//   count_sleep_  The count carries no data.
//   take_back_    The consumer writes running over its own mark, and it has no data for a
//                 notifier.
constexpr ::fixy::TextView kParkWordQuestions{"mark_parked_: store release: relaxed\n"
                                              "count_sleep_: read-modify-write acq_rel: acquire, release, relaxed\n"
                                              "take_back_: read-modify-write acq_rel: acquire\n"};

}  // namespace

int main() {
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(context());
    Deadline const deadline =
        Deadline::after(clock, eff::extract_bare_from_ctx<eff::Effect::Nondet>(context()), 1).expect("a clock reads");
    auto const with_deadline = [deadline](auto program) noexcept {
        return [deadline, program](model::Run run) noexcept { program(run, deadline); };
    };
    auto const with_bound = [](auto program, Bound bound) noexcept {
        return [program, bound](model::Run run) noexcept { program(run, bound); };
    };

    // The size for a person is test_model_park_word large.  Its result of 2026-12-23, in 3 s
    // of one core: no failure in 35057 executions and 76380 repeats.
    if (is_large_run()) {
        expect_success("a stop and two items", with_bound(run_stop<2>, core::some(deadline)));
        return 0;
    }
    // The checks of the orders take most of the time, so they are a test of their own.
    if (is_part_run("orders")) {
        expect_orders("WakeWord.h", kWakeWordQuestions, with_deadline(run_each_program));
        expect_orders("ParkWord.h", kParkWordQuestions, with_deadline(run_each_program));
        expect_orders("AsymmetricFence.h", "", with_deadline(run_each_program));
        return 0;
    }
    expect_success("a full batch", run_full_batch<>);
    expect_failure("a notify with no position", "an item before the position pays a wake",
                   run_full_batch<Notify::with_no_position>);
    expect_failure("a notify with no fence", "no thread can take a step", run_full_batch<Notify::with_no_fence>);
    expect_failure("a notify before the publish", "no thread can take a step",
                   run_full_batch<Notify::before_the_publish>);

    expect_success("a late notifier", with_deadline(run_late_notifier<>));
    expect_failure("a late notifier that takes each mark", "a park ended before its position",
                   with_deadline(run_late_notifier<Notify::of_any_park>));

    for (Bound const bound : core::FixedArray<Bound, 2>{Bound{core::none}, Bound{core::some(deadline)}}) {
        expect_success("a call", with_bound(run_call<>, bound));
        expect_failure("a wake before the call", "no thread can take a step",
                       with_bound(run_call<Call::wake_then_store>, bound));
        expect_failure("a call that notifies a position", "no thread can take a step",
                       with_bound(run_call<Call::store_then_notify_at>, bound));
        expect_failure("a park that reads no call", "no thread can take a step",
                       with_bound(run_call<Call::store_then_wake, Loop::parks_with_no_call>, bound));
        expect_failure("a pop before the read of the calls", "a call left an item of its caller in the ring",
                       with_bound(run_call<Call::store_then_wake, Loop::reads_calls_last>, bound));
    }
    expect_success("a stage with two notifiers", run_stage<>);
    expect_failure("a push with no fence", "no thread can take a step", run_stage<false, true>);
    expect_failure("a post with no fence", "no thread can take a step", run_stage<true, false>);

    expect_success("a stop and one item", with_bound(run_stop<1>, core::some(deadline)));
    expect_success("a stop and two items", with_bound(run_stop<2>, core::some(deadline)), {.preemptions = 1});
    return 0;
}
