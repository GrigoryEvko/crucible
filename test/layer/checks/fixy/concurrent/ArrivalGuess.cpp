// The compile-time checks of fixy/concurrent/ArrivalGuess.h: what a side learns from a sequence
// of messages, with no clock and no second thread.

#include <fixy/concurrent/ArrivalGuess.h>

#include <foundation/Transfer.h>
#include <foundation/core/Convert.h>
#include <foundation/core/WorkChain.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent::arrival_guess_checks {

using ::foundation::core::kNoWork;
using ::foundation::core::WorkSteps;
using Guess = detail::ArrivalGuess<8>;

// No thread shares what a side learned.
static_assert(!::foundation::transfer::Shareable<Guess>);

// The messages of one side: the multiplies from its send to the arrival of the answer.  Each
// one is least plus a part of spread, and the message late comes at the end of a row of polls.
// A poll takes the line away from the sender, so it finds a message by trip multiplies later
// than a look at the right time.
struct Messages final {
    std::uint64_t least = 0;
    std::uint64_t spread = 0;
    std::uint64_t trip = 0;
    int late = -1;

    [[nodiscard]] constexpr std::uint64_t arrival_of(int message) const noexcept {
        if (message == late) return detail::kLongestWait.raw() - 100;
        std::uint64_t const number = ::foundation::core::wrapping_narrow<std::uint64_t>(message);
        std::uint64_t const mixed = (number + 1) * 0x9E3779B97F4A7C15ULL >> 40;
        return least + mixed % (spread + 1);
    }
};

// What a side did with a sequence.
struct Learned final {
    std::uint64_t start = 0;
    std::uint64_t distance = 0;
    std::size_t looks_ahead = 0;
    int polled = 0;
    bool is_polling = false;
};

// Gives the message to the side as a receive does: a glance, then the looks or the polls.
constexpr void hear(Guess& guess, Messages const& messages, int message) noexcept {
    std::uint64_t const arrival = messages.arrival_of(message);
    if (guess.is_polling()) {
        guess.keep_poll((arrival + messages.trip + 7) / 8, kNoWork);
        return;
    }
    if (guess.has_glance()) {
        bool const is_there = guess.glance_after(kNoWork).raw() >= arrival;
        guess.note_glance(is_there);
        if (is_there) return;
    }
    std::uint64_t const start = guess.start_after(kNoWork).raw();
    for (std::size_t at = 0; at < 8; ++at) {
        if (start + at * guess.distance().raw() < arrival) continue;
        guess.keep_look(at);
        return;
    }
    guess.note_miss();
}

[[nodiscard]] constexpr Learned learn(Messages const& messages, int count) noexcept {
    Guess guess{};
    Learned learned{};
    for (int message = 0; message < count; ++message) {
        guess.learn();
        learned.polled += guess.is_polling() ? 1 : 0;
        hear(guess, messages, message);
    }
    guess.learn();
    learned.start = guess.start_after(kNoWork).raw();
    learned.distance = guess.distance().raw();
    learned.looks_ahead = guess.looks_ahead();
    learned.is_polling = guess.is_polling();
    return learned;
}

// The two ways (the polls and looks).  A trip of 40 multiplies is one inside an L3 group, and
// one of 120 is one between two groups.
inline constexpr Messages close_and_steady{.least = 100, .spread = 40, .trip = 40};
inline constexpr Messages close_and_spread{.least = 100, .spread = 200, .trip = 40};
inline constexpr Messages close_and_wide{.least = 100, .spread = 1000, .trip = 40};
inline constexpr Messages far_and_steady{.least = 300, .spread = 100, .trip = 120};
inline constexpr Messages far_and_spread{.least = 300, .spread = 200, .trip = 120};
inline constexpr Messages far_and_wide{.least = 300, .spread = 600, .trip = 120};

// Steady answers come by looks, and the side polls only its first phase and the short phases
// that measure again.
static_assert(learn(close_and_steady, 2000).polled <= 100 && learn(far_and_steady, 2000).polled <= 100);
// Answers that differ by many trips come by polls, apart from the trials of the looks.  Where
// the trip is long, looks still win at a spread of some trips.
static_assert(learn(close_and_wide, 4000).polled >= 3500);
static_assert(learn(far_and_wide, 2000).polled <= 100);

// The looks ahead: three at a small distance.  At one larger distance, fewer go ahead where
// the line of a message comes fast than where it comes late.
static_assert(learn(close_and_steady, 2000).looks_ahead == 3 && learn(far_and_steady, 2000).looks_ahead == 3);
static_assert(!learn(close_and_spread, 2000).is_polling && learn(close_and_spread, 2000).looks_ahead <= 1);
static_assert(!learn(far_and_spread, 2000).is_polling && learn(far_and_spread, 2000).looks_ahead == 3);

// The side finds its messages at one way and at one time, with one message that comes at the
// end of a row of polls or with none.  The late message stands at each place of the first
// poll phase, and at places of the first trial, of each block after it and of the next
// measure of the polls.
[[nodiscard]] consteval bool keeps_its_plan_after_one_late_message(Messages messages, int count) {
    Learned const steady = learn(messages, count);
    for (int late = 0; late + 128 < count; late += late < 20 ? 1 : 29) {
        messages.late = late;
        Learned const disturbed = learn(messages, count);
        std::uint64_t const moved =
            disturbed.start < steady.start ? steady.start - disturbed.start : disturbed.start - steady.start;
        if (disturbed.is_polling != steady.is_polling || disturbed.looks_ahead != steady.looks_ahead
            || moved > 2 * steady.distance || disturbed.polled > steady.polled + 48)
            return false;
    }
    return true;
}
static_assert(keeps_its_plan_after_one_late_message(close_and_steady, 560));
static_assert(keeps_its_plan_after_one_late_message(far_and_steady, 560));

// A message that waits at the first poll of its side tells no arrival, so the side starts its
// looks where it starts them without it.  When each message of a phase waited, the side looks
// at once.
[[nodiscard]] consteval std::uint64_t start_of_the_looks(int waiting, WorkSteps known) {
    Guess guess{};
    for (int message = 0; guess.is_polling(); ++message) {
        guess.keep_poll(message < waiting ? 0 : 50, kNoWork);
        guess.learn();
    }
    return guess.start_after(known).raw();
}
static_assert(start_of_the_looks(9, kNoWork) == start_of_the_looks(0, kNoWork));
static_assert(start_of_the_looks(0, kNoWork) > 0);
static_assert(start_of_the_looks(16, kNoWork) == 0);

// No count of a caller makes the chain before the first look longer than its bound.
static_assert(start_of_the_looks(0, WorkSteps{std::uint64_t{1000000}}) == detail::kLongestWait.raw());
static_assert(start_of_the_looks(0, WorkSteps{~std::uint64_t{0}}) == detail::kLongestWait.raw());

// The messages until the looks of a side start before `arrival` multiplies again.  Its first
// poll phase measured the step 300, which is 2400 multiplies, and each message after it comes
// at `arrival`.  The count is at most 20000.
[[nodiscard]] consteval int messages_to_forget_slow_answers(std::uint64_t arrival) {
    Guess guess{};
    while (guess.is_polling()) {
        guess.keep_poll(300, kNoWork);
        guess.learn();
    }
    int messages = 0;
    for (; messages < 20000 && guess.start_after(kNoWork).raw() > arrival * 5 / 4; ++messages) {
        hear(guess, Messages{.least = arrival}, messages);
        guess.learn();
    }
    return messages;
}
static_assert(messages_to_forget_slow_answers(100) < 100 && messages_to_forget_slow_answers(400) < 100);

// The messages until a side that heard fast answers has learned the time of slow ones: its
// looks start less than one row before them, and it does not poll.
[[nodiscard]] consteval int messages_to_learn_slow_answers() {
    constexpr Messages fast{.least = 100, .spread = 8, .trip = 40};
    constexpr Messages slow{.least = 2200, .spread = 8, .trip = 40};
    Guess guess{};
    for (int message = 0; message < 1000; ++message) {
        hear(guess, fast, message);
        guess.learn();
    }
    for (int message = 0; message < 20000; ++message) {
        std::uint64_t const start = guess.start_after(kNoWork).raw();
        if (!guess.is_polling() && start < 2210 && start + 8 * guess.distance().raw() > 2200) return message;
        hear(guess, slow, message);
        guess.learn();
    }
    return 20000;
}
static_assert(messages_to_learn_slow_answers() < 150);

// A glance that finds nothing changes no time, so steady messages keep the start of the looks.
[[nodiscard]] consteval bool keeps_its_start_after_an_empty_glance() {
    Guess guess{};
    while (guess.is_polling()) {
        guess.keep_poll(50, kNoWork);
        guess.learn();
    }
    while (!guess.has_glance()) {
        guess.keep_look(0);
        guess.learn();
    }
    std::uint64_t const start = guess.start_after(kNoWork).raw();
    guess.note_glance(false);
    return !guess.has_glance() && guess.start_after(kNoWork).raw() == start;
}
static_assert(keeps_its_start_after_an_empty_glance());

}  // namespace fixy::concurrent::arrival_guess_checks
