// Brief parks and parks with the barrier of the process beside each other, for one notifier
// with no fence (fixy/concurrent/ParkWord.h).
//
// The drain of the trace ring parks in both ways on one word.  While ops come, its park is
// brief and takes a fence of its own processor.  An idle drain parks with no deadline and
// takes the expedited barrier.  The record of an op runs only a barrier of the compiler
// between its publish and its load of the word.  So a record that read the mark of a brief
// park can come late, when the drain is in the park with no deadline.  No wake is lost there:
// the barrier makes the publish of the late record visible before the test of that park.
//
// The fence is the expedited kind of fixy/concurrent/AsymmetricFence.h, whose heavy side
// reaches the system call.  The checker runs the barrier in its place (test/model/Memory.h).
// The barrier is in conflict with each step, and the reduction of the search knows that
// (test/model/Operation.h).
//
// The process can register for the barrier on another thread, while the drain already parks (the
// late registration of fixy/concurrent/AsymmetricFence.h).  Up to the publish of the registration
// each park of the drain is brief, and behind it an idle drain parks with no deadline.  The part
// late has the two orders of the publish and of each park, and a registration that never comes.  In
// the wrong form, the drain parks with no deadline before the publish, and a wake is lost.
//
// Only the preset tsan builds this test, and it runs three parts: the parks with no argument, the
// loop of the drain as the part drain, and the late registration as the part late.  No preset runs
// the large sizes.
//
// test_model_park_word.cpp has the parks of one kind, and the wrong orders of their code.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/AsymmetricFence.h>
#include <fixy/concurrent/ParkWord.h>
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
using cc::BriefDeadline;
using cc::ParkEnd;
using ::foundation::os::WakePosition;
using model::expect_failure;
using model::expect_success;

[[nodiscard]] ::fixy::BgLoadCtx context() noexcept { return ::fixy::BgLoadCtx{eff::testing::bg()}; }

// What a program takes from outside its executions: the fence of the notifier, the fence of
// the parks, and the deadline of a brief park.
struct Tools final {
    cc::AsymmetricFence notifier;
    cc::AsymmetricFence parker;
    BriefDeadline brief;
};

constexpr std::uint32_t kMostItems = 3;
using ItemPlace = ::fixy::Index<kMostItems + 1>;

// A stream of items, the calls and the stops of its consumer, and the word of its park.
struct Stream final {
    explicit Stream(Tools const& tools) noexcept
        : notifier{cc::mint_park_seed(context(), tools.notifier)},
          parker{cc::mint_park_seed(context(), tools.parker)},
          brief{tools.brief} {}

    core::Atomic<std::uint32_t> head{0};
    core::Atomic<std::uint32_t> calls{0};
    core::Atomic<std::uint32_t> stops{0};
    // Plain data, so a head that gives no order with its item is a race.
    ::fixy::FixedArray<std::uint32_t, kMostItems + 1> items{};
    ::foundation::os::WakeWord word{};
    cc::WordParker notifier;
    cc::WordParker parker;
    BriefDeadline brief;

    void publish(std::uint32_t position) noexcept {
        items.set(ItemPlace::check(position).expect("an item of the stream"), position);
        head.store_release(position);
        notifier.notify_at(word, WakePosition{position});
    }
    void publish_each(std::uint32_t count) noexcept {
        for (std::uint32_t position = 1; position <= count; ++position)
            publish(position);
    }
    void call() noexcept {
        static_cast<void>(calls.fetch_add_acq_rel(1));
        word.wake();
    }
    void stop() noexcept {
        stops.store_release(1);
        word.wake();
    }
    void require_items(model::Run run, std::uint32_t last) const noexcept {
        for (std::uint32_t position = 1; position <= last; ++position)
            run.require(items.at(ItemPlace::check(position).expect("an item of the stream")) == position,
                        "the consumer has the head and not its items");
    }
};

// One when a notifier paid a futex wake for the park.
[[nodiscard]] std::uint32_t wakes_of(ParkEnd end) noexcept {
    return end == ParkEnd::woken || end == ParkEnd::raced_a_wake ? 1 : 0;
}

// The two positions at which the consumer parks, and the items that the producer publishes.
struct TwoParks final {
    std::uint32_t brief = 0;
    std::uint32_t unbounded = 0;
    std::uint32_t items = 0;
};

// The consumer parks briefly, and then with no deadline.  Each notify can come late, also when
// it read the mark of the first park.
void run_two_parks(model::Run run, Tools const& tools, TwoParks parks) noexcept {
    Stream stream{tools};
    std::uint32_t paid = 0;
    run.threads([&]() noexcept { stream.publish_each(parks.items); },
                [&]() noexcept {
                    auto const has_reached = [&stream](std::uint32_t position) noexcept {
                        return stream.head.load_acquire() >= position;
                    };
                    ParkEnd const first = stream.parker.park_at_briefly(
                        context(), stream.word, WakePosition{parks.brief}, stream.brief,
                        [has_reached, parks]() noexcept { return has_reached(parks.brief); });
                    if (first != ParkEnd::deadline_passed)
                        run.require(has_reached(parks.brief), "a park ended before its position");
                    ParkEnd const second =
                        stream.parker.park_at(context(), stream.word, WakePosition{parks.unbounded}, core::none,
                                              [has_reached, parks]() noexcept { return has_reached(parks.unbounded); });
                    run.require(has_reached(parks.unbounded), "a park ended before its position");
                    stream.require_items(run, parks.unbounded);
                    paid = wakes_of(first) + wakes_of(second);
                });
    run.require(stream.word.count_wakes() == paid, "a park paid a wake that did not end it");
}

// The barrier of the park comes before the mark, so it orders nothing.
void run_early_barrier(model::Run run, Tools const& tools, cc::AsymmetricFence early) noexcept {
    Stream stream{tools};
    run.threads([&]() noexcept { stream.publish(1); },
                [&]() noexcept {
                    early.heavy();
                    static_cast<void>(
                        stream.parker.park_at(context(), stream.word, WakePosition{1}, core::none,
                                              [&stream]() noexcept { return stream.head.load_acquire() >= 1; }));
                });
}

// What a drain did: the items that it took, and the wakes that its parks cost.
struct Drained final {
    std::uint32_t taken = 0;
    std::uint32_t paid = 0;
};

// The loop of DrainTraceRingFn with no spin, where a full batch has two items.  It ends at a stop,
// or when it took the item last.  A last of zero is no item.
[[nodiscard]] Drained drain_stream(model::Run run, Stream& stream, std::uint32_t last) noexcept {
    Drained drained{};
    std::uint32_t calls_taken = 0;
    while (stream.stops.load_acquire() == 0) {
        std::uint32_t const called = stream.calls.load_acquire();
        std::uint32_t const reached = stream.head.load_acquire();
        bool const is_idle = reached == drained.taken && called == calls_taken;
        drained.taken = reached;
        calls_taken = called;
        stream.require_items(run, reached);
        if (last != 0 && reached == last) return drained;
        std::uint32_t const position = reached + (is_idle ? 1U : 2U);
        auto const has_work = [&stream, position, calls_taken]() noexcept {
            return stream.head.load_acquire() >= position || stream.stops.load_acquire() != 0
                || stream.calls.load_acquire() != calls_taken;
        };
        // The wait of the drain parks until its test holds or a deadline passes.
        while (!has_work()) {
            ParkEnd const end =
                is_idle ? stream.parker.park_at(context(), stream.word, WakePosition{position}, core::none, has_work)
                        : stream.parker.park_at_briefly(context(), stream.word, WakePosition{position}, stream.brief,
                                                        has_work);
            drained.paid += wakes_of(end);
            if (end == ParkEnd::deadline_passed) break;
        }
    }
    drained.taken = stream.head.load_acquire();
    stream.require_items(run, drained.taken);
    return drained;
}

// The producer publishes its items and does nothing more, and the drain takes each one.
void run_items(model::Run run, Tools const& tools, std::uint32_t count) noexcept {
    Stream stream{tools};
    Drained drained{};
    run.threads([&]() noexcept { stream.publish_each(count); },
                [&]() noexcept { drained = drain_stream(run, stream, count); });
    run.require(drained.taken == count, "the drain left an item");
    run.require(stream.word.count_wakes() == drained.paid, "a park paid a wake that did not end it");
}

// The producer calls the drain between two items, and then it stops the drain.
void run_call_and_stop(model::Run run, Tools const& tools) noexcept {
    Stream stream{tools};
    Drained drained{};
    run.threads(
        [&]() noexcept {
            stream.publish(1);
            stream.call();
            stream.publish(2);
            stream.stop();
        },
        [&]() noexcept { drained = drain_stream(run, stream, 0); });
    run.require(drained.taken == 2, "a stop left an item of its caller in the ring");
    run.require(stream.word.count_wakes() == drained.paid, "a park paid a wake that did not end it");
}

// The stop comes from a thread that is not the producer.
void run_foreign_stop(model::Run run, Tools const& tools, std::uint32_t count) noexcept {
    Stream stream{tools};
    Drained drained{};
    run.threads([&]() noexcept { stream.publish_each(count); }, [&]() noexcept { stream.stop(); },
                [&]() noexcept { drained = drain_stream(run, stream, 0); });
    run.require(stream.word.count_wakes() == drained.paid, "a park paid a wake that did not end it");
}

// When an idle drain parks with no deadline: behind the publish of the registration, or at once.
enum class LatePark : std::uint8_t {
    behind_the_publish,
    at_once,
};

// Whether the third thread registers the process.  The kernel can refuse it after a good answer to
// the question of the create.
enum class Registration : std::uint8_t {
    comes,
    never_comes,
};

// The brief parks that can end at their deadline while the drain still reads old values.  The
// checker lets a load read an old value for ever, and a processor makes each store visible in
// finite time.  So behind these parks the program runs the barrier of the checker, which makes each
// earlier store visible.  It stands for that time alone: the drain of the product has no such step,
// and the wrong form never comes to it, because its park has no deadline.
constexpr std::uint32_t kPassesOfOldValues = 2;

// A drain that takes one item or more at a time, whose process registers on a third thread.  before
// holds the parker of a drain that does not wait for the publish: no barrier can run there, so it
// has only a fence of its own processor.
void run_late_registration(model::Run run, Tools const& tools, Tools const& before, std::uint32_t count, LatePark form,
                           Registration registration) noexcept {
    Stream stream{tools};
    cc::WordParker const early{cc::mint_park_seed(context(), before.parker)};
    core::Atomic<std::uint32_t> registered{0};
    std::uint32_t taken = 0;
    std::uint32_t paid = 0;
    run.threads(
        [&]() noexcept { stream.publish_each(count); },
        [&]() noexcept {
            if (registration == Registration::comes) registered.store_release(1);
        },
        [&]() noexcept {
            std::uint32_t passes = 0;
            while (taken != count) {
                taken = stream.head.load_acquire();
                stream.require_items(run, taken);
                auto const has_work = [&stream, next = taken + 1]() noexcept {
                    return stream.head.load_acquire() >= next;
                };
                while (taken != count && !has_work()) {
                    WakePosition const position{taken + 1};
                    bool const is_registered = registered.load_acquire() != 0;
                    ParkEnd const end =
                        is_registered ? stream.parker.park_at(context(), stream.word, position, core::none, has_work)
                        : form == LatePark::at_once
                            ? early.park_at(context(), stream.word, position, core::none, has_work)
                            : stream.parker.park_at_briefly(context(), stream.word, position, stream.brief, has_work);
                    paid += wakes_of(end);
                    passes += end == ParkEnd::deadline_passed ? 1 : 0;
                    if (passes == kPassesOfOldValues) {
                        passes = 0;
                        tools.parker.heavy();
                    }
                }
            }
        });
    run.require(taken == count, "the drain left an item");
    run.require(stream.word.count_wakes() == paid, "a park paid a wake that did not end it");
}

// The deadline of a brief park passes only when no thread can take a step, so a drain that parks
// briefly for ever ends each search.
constexpr model::Limits kLateSearch{.has_far_deadlines = true};

// A search with no bound of the preemptions.  Only the drain with a call and a stop needs a bound:
// its whole search does not end in 10,000,000 executions.
constexpr model::Limits kEach{};

}  // namespace

int main() {
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(context());
    auto const nondet = eff::extract_bare_from_ctx<eff::Effect::Nondet>(context());
    BriefDeadline const brief =
        BriefDeadline::after(clock, nondet, BriefDeadline::Bound::constant<1>()).expect("a clock reads");
    cc::AsymmetricFence const expedited = cc::mint_asymmetric_fence(context());
    if (expedited.kind() != cc::FenceKind::expedited) ::fixy::fatal("the kernel of the host has no expedited barrier");
    // The two sides of the drain and the recorder.  In the wrong form, the park with no deadline
    // takes only a fence of its own processor, as a brief park does.
    Tools const right{.notifier = expedited, .parker = expedited, .brief = brief};
    Tools const wrong{.notifier = expedited, .parker = cc::mint_fenced_fence(context()), .brief = brief};

    auto const two_parks = [](Tools const& tools, TwoParks parks) noexcept {
        return [&tools, parks](model::Run run) noexcept { run_two_parks(run, tools, parks); };
    };
    auto const items = [](Tools const& tools, std::uint32_t count) noexcept {
        return [&tools, count](model::Run run) noexcept { run_items(run, tools, count); };
    };
    auto const call_and_stop = [&right](model::Run run) noexcept { run_call_and_stop(run, right); };
    auto const foreign_stop = [&right](model::Run run) noexcept { run_foreign_stop(run, right, 1); };
    auto const early_barrier = [&wrong, expedited](model::Run run) noexcept {
        run_early_barrier(run, wrong, expedited);
    };
    constexpr TwoParks kRising{.brief = 1, .unbounded = 2, .items = 2};
    constexpr TwoParks kFalling{.brief = 2, .unbounded = 1, .items = 2};
    // One mark for both parks.  A late notifier takes the mark of the second one, whose position
    // it reached.
    constexpr TwoParks kLevel{.brief = 2, .unbounded = 2, .items = 2};

    // The size for a person is test_model_park_barrier large.  Its result of 2026-12-31, in two
    // minutes of one core: no failure in 151308 executions of the drain of three items, with no
    // bound, and in 3565258 of the call and the stop.
    if (model::is_large_run()) {
        expect_success("a drain of three items", items(right, 3), kEach);
        expect_success("a drain, a call and a stop", call_and_stop,
                       model::Limits{.executions = 10000000, .preemptions = 3});
        return 0;
    }
    if (model::is_part_run("drain")) {
        expect_failure("a drain with no barrier", "no thread can take a step", items(wrong, 1), kEach);
        expect_success("a drain of one item", items(right, 1), kEach);
        expect_success("a drain of two items", items(right, 2), kEach);
        expect_success("a drain and a stop of a third thread", foreign_stop, kEach);
        expect_success("a drain, a call and a stop", call_and_stop, model::Limits{.preemptions = 1});
        return 0;
    }
    if (model::is_part_run("late")) {
        auto const late = [&right, &wrong](std::uint32_t count, LatePark form, Registration registration) noexcept {
            return [&right, &wrong, count, form, registration](model::Run run) noexcept {
                run_late_registration(run, right, wrong, count, form, registration);
            };
        };
        expect_failure("a park with no deadline before the registration", "no thread can take a step",
                       late(1, LatePark::at_once, Registration::comes), kLateSearch);
        expect_success("a late registration beside one item",
                       late(1, LatePark::behind_the_publish, Registration::comes), kLateSearch);
        expect_success("a late registration beside two items",
                       late(2, LatePark::behind_the_publish, Registration::comes), kLateSearch);
        expect_success("a registration that never comes",
                       late(2, LatePark::behind_the_publish, Registration::never_comes), kLateSearch);
        return 0;
    }
    expect_failure("a brief park at 1 and one at 2 with no barrier", "no thread can take a step",
                   two_parks(wrong, kRising), kEach);
    expect_failure("a brief park at 2 and one at 1 with no barrier", "no thread can take a step",
                   two_parks(wrong, kFalling), kEach);
    expect_failure("a barrier before the mark", "no thread can take a step", early_barrier, kEach);
    expect_success("a brief park at 1 and one at 2", two_parks(right, kRising), kEach);
    expect_success("a brief park at 2 and one at 1", two_parks(right, kFalling), kEach);
    expect_success("two parks at one position", two_parks(right, kLevel), kEach);
    return 0;
}
