// No wake of the event count of fixy/concurrent/EventCount.h is lost, in each
// execution of some small programs.
//
// A waiter that sleeps for ever leaves no thread with a step, and that is a failure
// of the search.  The data behind each condition is plain, so a condition that gives
// no order with its data is a race.  The kernel gives a waiter no knowledge of its
// waker (test/model/Runtime.h), so each order comes from the event count itself.
//
// Then come programs with a futex word alone.  They show that the futex door of the
// checker finds a wake that comes before the store, and a wake of too few sleepers.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Time.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/AtomicWord.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace eff = ::foundation::effects;
namespace core = ::foundation::core;
namespace cc = ::fixy::concurrent;
using cc::EventCount;
using cc::EventWait;
using cc::EventWaitEnd;
using ::fixy::futex::Deadline;
using ::fixy::futex::FutexWord;
using core::detail::WordOrder;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using model::is_large_run;
using model::is_part_run;

using cc::operator""_us;
using ParkAtOnce = cc::SpinFor<0_us>;

[[nodiscard]] ::fixy::BgLoadCtx const& context() noexcept {
    static constexpr ::fixy::BgLoadCtx ctx{eff::testing::bg()};
    return ctx;
}

// A signal can end two sleeps of each thread.
constexpr model::Limits kWithSignals{.interrupted_waits = 2};

// A number of tokens, each with a word of plain data.
struct Shelf final {
    core::Atomic<std::uint32_t> tokens{0};
    std::uint32_t data = 0;
    EventCount events{};

    [[nodiscard]] bool take() noexcept {
        for (std::uint32_t held = tokens.load_acquire(); held != 0; held = tokens.load_acquire())
            if (tokens.cas_acq_rel(held, held - 1).is_ok()) return true;
        return false;
    }
    void wait_for_token() noexcept {
        cc::wait_for<ParkAtOnce>(context(), events, [this]() noexcept { return take(); });
    }
};

// One waiter and one notifier.
void run_one_waiter(model::Run run) noexcept {
    Shelf shelf{};
    run.threads(
        [&]() noexcept {
            shelf.wait_for_token();
            run.require(shelf.data == 7, "the waiter has the token and not the data");
        },
        [&]() noexcept {
            shelf.data = 7;
            static_cast<void>(shelf.tokens.fetch_add_acq_rel(1));
            shelf.events.notify_one(context());
        });
}

// A condition with relaxed order.  A waiter that the event count woke sees each store
// before the notify, because the epoch gives that order.
void run_relaxed_condition(model::Run run) noexcept {
    model::Cell ready{};
    std::uint32_t data = 0;
    EventCount events{};
    run.threads(
        [&]() noexcept {
            EventWait const entry = events.prepare_wait();
            if (ready.load<WordOrder::relaxed>() != 0) return;
            if (entry.commit_wait(context(), core::none) != EventWaitEnd::notified) return;
            run.require(ready.load<WordOrder::relaxed>() != 0, "a woken waiter does not see the condition");
            run.require(data == 7, "a woken waiter does not see the data");
        },
        [&]() noexcept {
            data = 7;
            ready.store<WordOrder::relaxed>(1);
            events.notify_one(context());
        });
}

// Two waiters, and one notifier that gives two tokens and wakes all.
void run_wake_of_all(model::Run run) noexcept {
    Shelf shelf{};
    auto wait = [&]() noexcept {
        shelf.wait_for_token();
        run.require(shelf.data == 7, "a waiter has a token and not the data");
    };
    run.threads(wait, wait, [&]() noexcept {
        shelf.data = 7;
        static_cast<void>(shelf.tokens.fetch_add_acq_rel(2));
        shelf.events.notify_all(context());
    });
}

// Two waiters, and one notifier that gives two tokens, each with a wake of one waiter.
void run_two_wakes(model::Run run) noexcept {
    Shelf shelf{};
    auto wait = [&]() noexcept { shelf.wait_for_token(); };
    run.threads(wait, wait, [&]() noexcept {
        for (int token = 0; token < 2; ++token) {
            static_cast<void>(shelf.tokens.fetch_add_acq_rel(1));
            shelf.events.notify_one(context());
        }
    });
}

// One waiter that takes two tokens, and two notifiers with one token each.
void run_two_notifiers(model::Run run) noexcept {
    Shelf shelf{};
    auto notify = [&]() noexcept {
        static_cast<void>(shelf.tokens.fetch_add_acq_rel(1));
        shelf.events.notify_one(context());
    };
    run.threads(
        [&]() noexcept {
            shelf.wait_for_token();
            shelf.wait_for_token();
        },
        notify, notify);
}

// Two tokens and one wake.  The second waiter sleeps for ever.
void run_one_wake_for_two(model::Run run) noexcept {
    Shelf shelf{};
    auto wait = [&]() noexcept { shelf.wait_for_token(); };
    run.threads(wait, wait, [&]() noexcept {
        static_cast<void>(shelf.tokens.fetch_add_acq_rel(2));
        shelf.events.notify_one(context());
    });
}

// A wait with a deadline ends in each execution, with a notifier or with none.
template <bool HasNotifier>
void run_deadline(model::Run run, Deadline deadline) noexcept {
    EventCount events{};
    bool is_notified = false;
    std::uint32_t data = 0;
    run.threads(
        [&]() noexcept {
            EventWait const entry = events.prepare_wait();
            is_notified = entry.commit_wait(context(), core::some(deadline)) == EventWaitEnd::notified;
            if (is_notified) run.require(data == 7, "a wait with a deadline has the notify and not the data");
        },
        [&]() noexcept {
            data = 7;
            if constexpr (HasNotifier) events.notify_one(context());
        });
    if constexpr (!HasNotifier) run.require(!is_notified, "a wait with no notifier says that one came");
}

// A futex word with no event count.

enum class WakeOrder : std::uint8_t {
    store_then_wake,
    wake_then_store,
};

template <WakeOrder Order>
void run_futex_word(model::Run run) noexcept {
    FutexWord word{0};
    run.threads(
        [&]() noexcept {
            while (word.load_acquire() == 0)
                static_cast<void>(::fixy::futex::wait(context(), word, 0).expect("the word is valid"));
        },
        [&]() noexcept {
            if constexpr (Order == WakeOrder::wake_then_store)
                static_cast<void>(::fixy::futex::wake_all(context(), word).expect("the word is valid"));
            word.store_release(1);
            if constexpr (Order == WakeOrder::store_then_wake)
                static_cast<void>(::fixy::futex::wake_all(context(), word).expect("the word is valid"));
        });
}

template <bool WakesAll>
void run_two_sleepers(model::Run run) noexcept {
    FutexWord word{0};
    auto wait = [&]() noexcept {
        while (word.load_acquire() == 0)
            static_cast<void>(::fixy::futex::wait(context(), word, 0).expect("the word is valid"));
    };
    run.threads(wait, wait, [&]() noexcept {
        word.store_release(1);
        auto const woken =
            WakesAll ? ::fixy::futex::wake_all(context(), word) : ::fixy::futex::wake_one(context(), word);
        run.require(woken.is_ok(), "the word is valid");
    });
}

// Two waiters and two notifiers, each with one token and a wake of one waiter.
void run_two_of_each(model::Run run) noexcept {
    Shelf shelf{};
    auto wait = [&]() noexcept { shelf.wait_for_token(); };
    auto notify = [&]() noexcept {
        static_cast<void>(shelf.tokens.fetch_add_acq_rel(1));
        shelf.events.notify_one(context());
    };
    run.threads(wait, wait, notify, notify);
}

// One of the small programs.  The check of the orders runs each of them.
void run_each_program(model::Run run, Deadline deadline) noexcept {
    switch (run.pick(5)) {
        case 0:
            return run_one_waiter(run);
        case 1:
            return run_relaxed_condition(run);
        case 2:
            return run_deadline<true>(run, deadline);
        case 3:
            return run_deadline<false>(run, deadline);
        default:
            return run_wake_of_all(run);
    }
}

// The orders of EventCount.h that no program here needs, one at a time.  Each other
// order of the header is necessary: a weaker one loses a wake, or it gives a waiter the
// notify and not the data.
//
//   prepare_wait, wake_   The fence of the same thread gives the order.  The seq_cst
//                         fence after the entry orders the entry and the epoch before
//                         the test of the condition.  The fence before the add of the
//                         notifier gives the add its release order.
//   notify_one, notify_all, leave_
//                         The count of the waiters carries no data.  A notifier only
//                         compares it with zero.
//
// Two of these orders together can still be necessary, and so can one of them in a
// larger program.  So this list is a question for a person and no permission.
constexpr ::fixy::TextView kQuestions{"prepare_wait: read-modify-write acq_rel: acquire, release, relaxed\n"
                                      "prepare_wait: load acquire: relaxed\n"
                                      "notify_one: load acquire: relaxed\n"
                                      "notify_all: load acquire: relaxed\n"
                                      "wake_: read-modify-write acq_rel: acquire, release, relaxed\n"
                                      "leave_: read-modify-write acq_rel: acquire, release, relaxed\n"};

// The sizes for a person.  The command is
//
//   test_model_event_count large
//
// Its result of 2026-12-22, in 36 s of one core: no failure.
//   two wakes of one waiter      56042 executions and 172815 repeats
//   a wake of all with signals   2888 executions and 5866 repeats
//   two of each                  221476 executions and 897887 repeats
void check_large_programs() noexcept {
    constexpr model::Limits kLarge{.executions = 1000000000};
    expect_success("two wakes of one waiter", run_two_wakes, kLarge);
    expect_success("a wake of all with signals", run_wake_of_all, {.executions = 1000000000, .interrupted_waits = 1});
    expect_success("two of each", run_two_of_each, kLarge);
}

}  // namespace

int main() {
    if (is_large_run()) {
        check_large_programs();
        return 0;
    }
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(context());
    Deadline const deadline =
        Deadline::after(clock, eff::extract_bare_from_ctx<eff::Effect::Nondet>(context()), 1).expect("a clock reads");
    // The check of the orders takes most of the time, so it is a test of its own.
    if (is_part_run("orders")) {
        expect_orders("EventCount.h", kQuestions, [&](model::Run run) noexcept { run_each_program(run, deadline); });
        return 0;
    }
    expect_success("one waiter", run_one_waiter);
    expect_success("one waiter with signals", run_one_waiter, kWithSignals);
    expect_success("a relaxed condition", run_relaxed_condition);
    expect_success("a wake of all", run_wake_of_all);
    expect_success("two notifiers", run_two_notifiers);
    expect_failure("one wake for two waiters", "no thread can take a step", run_one_wake_for_two);
    expect_success("a deadline", [&](model::Run run) noexcept { run_deadline<true>(run, deadline); });
    expect_success("a deadline with no notifier", [&](model::Run run) noexcept { run_deadline<false>(run, deadline); });

    expect_success("a futex word", run_futex_word<WakeOrder::store_then_wake>);
    expect_failure("a wake before the store", "no thread can take a step", run_futex_word<WakeOrder::wake_then_store>);
    expect_success("two sleepers", run_two_sleepers<true>);
    expect_failure("one wake for two sleepers", "no thread can take a step", run_two_sleepers<false>);
    return 0;
}
