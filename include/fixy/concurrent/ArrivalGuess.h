#pragma once

// When a side of a wire of turns looks for its next message (fixy/concurrent/TurnWire.h).
//
//   guess.learn()                   reads how the last receive found its message
//   guess.is_polling()              true when the next message comes by polls
//   guess.polled_messages()         the messages that came by polls so far
//   guess.start_after(known)        the multiplies from the last send to the first look
//   guess.distance()                the multiplies from look to look
//   guess.looks_ahead()             the looks that start before the test of an earlier one
//   guess.has_glance(), guess.glance_after(known)
//                                   the rare read of the poll place before the looks
//   guess.keep_look(at), guess.keep_poll(step, known)
//                                   how this receive found its message
//   guess.note_glance(is_there), guess.note_miss()
//                                   a glance, and looks that found nothing
//
// Time with no clock
//   Each time is a count of multiplies in a chain (foundation/core/WorkChain.h).  The chain
//   starts when the core knows the item that this side sent last.  A side needs no fact of
//   the host: no length of a pause and no length of a trip.
//
// Looks
//   The looks at one message start at a learned time and stand a learned distance apart.
//   After a hit of the first look they start earlier, and after a hit of a late look they
//   start later.  A hit makes the distance a little smaller, and a miss makes it larger.
//   The two balance at one miss in 17 messages.
//
// Looks ahead
//   The core guesses at which look a row ends.  After a wrong guess it starts no more looks
//   until the line of a look comes.  So the test of a look stands behind some later looks.
//   But a store leaves the core only after each earlier instruction, and the chains of these
//   later looks are earlier than the reply.  So each look ahead costs its distance, less the
//   time in which the line of the message comes.  When kMostAhead looks fit into the least
//   time of a line, that many go ahead.  At a larger distance, as many go ahead as fit into
//   the gain of the looks over the polls, because that gain grows with the time of a line.
//
// Polls and looks
//   Looks are better when the arrivals stand close together, and polls are better when they
//   differ by more than the looks cover at a small distance.  How much is too much depends on
//   the trip between the two cores.  So the side measures the mean time at which each way
//   finds its messages, and takes the better one.  Both are counts of the same multiplies.
//   - The side starts with a poll phase of kFirstPhase messages.  Each step of a poll waits
//     for a chain of kPollDistance multiplies, so the count of the steps gives the arrival.
//   - A trial of the looks follows, for one block of messages.  It starts around the mean
//     arrival, with a distance that covers the spread of the arrivals.
//   - The side weighs each block of looks.  They must win by a part of the spread, because
//     the two means scatter with it.  When they lose, the next poll phase is twice as long,
//     up to kLongestPhase messages.
//   - After some blocks that the looks won, the side measures the polls again in a short
//     phase, and it then goes on with the looks where it was.
//   A message that already waits at the first poll, as the first question often does, came at
//   an unknown time, so it counts for no arrival.  When each message of a phase waited, the
//   side has nothing to weigh, and it looks at once.
//
// One very late message
//   A thread that loses its core gives one arrival that is hundreds of times later than the
//   others.  An arrival far from the mean counts only as one that stands at the edge of what
//   the side saw before, and a missed look counts as one just after the last look.  So one
//   such message changes no decision.
//
// Glance
//   A hit of the first look tells that the message was there, and not since when.  So steady
//   answers that become much faster would leave the start late: it falls only by a part of the
//   distance for each message.  After kRowOfHits such hits in a row, the side reads the poll
//   place one time at half of its start.  If the message is there, the start falls to that
//   time, and the next message gets a glance too.  If it is not there, nothing changes.  A
//   glance costs at most one trip more, for one message of kRowOfHits.
//   bench/bench_dialog.cpp has a row for this: steady work of 2000 multiplies on each side ends
//   at once.  In three runs on an EPYC 9754, a trip inside one L3 group then took 207 to 354 ns
//   over the messages 100 to 300, and its usual 85 to 96 ns after them.  Between two L3 groups it
//   took 383 to 1571 ns there, 245 to 300 ns over the messages 300 to 1000, and its usual 250 to
//   260 ns after them.
//
// Place of the learning
//   A receive only keeps how it found its message.  The next receive learns from it before
//   its looks, in the time in which the side waits.  So no reply waits for the learning.  No
//   step of a message divides, because the reply would wait for the end of the division.  The
//   weighing of a block is rare, so it is a call.

#include <foundation/Transfer.h>
#include <foundation/core/Convert.h>
#include <foundation/core/WorkChain.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent::detail {

using ::foundation::core::WorkSteps;

// The multiplies of one step of a poll, and the steps of one receive, at most.
inline constexpr WorkSteps kPollDistance{std::uint64_t{8}};
inline constexpr std::uint64_t kMostPolls = 400;
// The multiplies of a row of polls, and of the chain before the first look, at most (the
// waits of fixy/concurrent/TurnWire.h).
inline constexpr WorkSteps kLongestWait{kMostPolls * kPollDistance.raw()};

// What a poll phase measured: the mean arrival of its messages, and their mean distance from
// it.  The unit is that of ArrivalGuess.  Each function is O(1).
class[[= ::foundation::transfer::not_shareable{}]] PolledArrivals final {
    static constexpr std::int32_t kRecent = 16;
    static constexpr std::int32_t kMostCount = 256;

    std::int64_t mean_ = 0;
    std::int64_t spread_ = 0;
    std::int32_t count_ = 0;
    std::int32_t pad_ = 0;

    // An arrival moves the two means by one part in 2^shift.
    [[nodiscard]] constexpr std::int32_t shift_() const noexcept {
        if (count_ < 4) return count_ < 2 ? 0 : 1;
        if (count_ < kRecent) return count_ < 8 ? 2 : 3;
        if (count_ < 64) return 4;
        return count_ < kMostCount ? 6 : 8;
    }

public:
    [[nodiscard]] constexpr bool is_empty() const noexcept { return count_ == 0; }
    [[nodiscard]] constexpr std::int64_t mean() const noexcept { return mean_; }
    [[nodiscard]] constexpr std::int64_t spread() const noexcept { return spread_; }

    // Adds an arrival.  One that stands further from the mean than four spreads, half of the
    // mean and room counts as one that stands there (one very late message).  The first arrival
    // has no mean to stand near, so a second one far below it takes its place.
    constexpr void add(std::int64_t arrival, std::int64_t room) noexcept {
        if (count_ < kMostCount) ++count_;
        if (count_ == 1 || (count_ == 2 && arrival < mean_ / 4)) {
            mean_ = arrival;
            spread_ = 0;
            return;
        }
        std::int64_t const off = arrival - mean_;
        std::int64_t const most = 4 * spread_ + (mean_ < 0 ? -mean_ : mean_) / 2 + room;
        std::int64_t const kept = off < -most ? -most : off > most ? most : off;
        mean_ += kept >> shift_();
        spread_ += ((kept < 0 ? -kept : kept) - spread_) >> shift_();
    }

    // Lets the next arrivals count as much as all arrivals before them.
    constexpr void measure_again() noexcept {
        if (count_ > kRecent) count_ = kRecent;
    }
};

// The times are counts of multiplies from the last send of the side, in parts of 1 / kOne.
// LookCount is the count of the look places of a message.  Each function is O(1).
template <std::size_t LookCount>
class[[= ::foundation::transfer::not_shareable{}]] ArrivalGuess final {
    static constexpr std::int64_t kOne = 256;
    static constexpr std::int64_t kLeastDistance = 8 * kOne;
    static constexpr std::int64_t kFirstDistance = 12 * kOne;
    static constexpr std::int64_t kMostDistance = 128 * kOne;
    static constexpr std::int64_t kLooks = static_cast<std::int64_t>(LookCount);
    // The messages of the first poll phase and of the longest one, and the first messages of
    // each phase, which count for no arrival, because the other side can still be about to
    // start.
    static constexpr std::int32_t kFirstPhase = 16;
    static constexpr std::int32_t kLongestPhase = 4096;
    static constexpr std::int32_t kStartOfPhase = 4;
    // The messages of one weighing of the looks, and the blocks between two measures of the
    // polls.
    static constexpr std::int32_t kBlock = 64;
    static constexpr std::int32_t kFirstBlocks = 4;
    static constexpr std::int32_t kMostBlocks = 64;
    // The hits of the first look in a row before a glance.
    static constexpr std::int32_t kRowOfHits = 64;
    // The most looks ahead, and the least time of the line of a message: the one between two
    // cores of one L3 group.  The looks ahead can take that time in each place, so a trial,
    // which knows no gain yet, counts with it.
    static constexpr std::int64_t kMostAhead = 3;
    static constexpr std::int64_t kLeastLine = 40 * kOne;

    // How the last receive found its message, until learn() reads it.
    enum class Found : std::uint8_t {
        nothing,
        by_look,
        by_poll,
        by_first_poll,
    };

    std::int64_t start_ = 0;
    std::int64_t distance_ = kFirstDistance;
    PolledArrivals polled_{};
    // The sum of the times at which the looks of this block found their messages.
    std::int64_t looked_ = 0;
    // The look, or the time of the poll, that found the last message.
    std::int64_t found_at_ = 0;
    // The messages that came by polls, for a report.
    std::uint64_t polled_messages_ = 0;
    // The messages until the end of this poll phase or block, and the length of this poll phase
    // or of the last one that the looks lost.
    std::int32_t left_ = kFirstPhase;
    std::int32_t phase_ = kFirstPhase;
    // The blocks since the last poll phase, and the blocks before the next measure of the
    // polls.
    std::int32_t blocks_ = 0;
    std::int32_t most_blocks_ = kFirstBlocks;
    // The hits of the first look in a row, the place of the next glance in eighths of the start,
    // or 0 for no glance, and whether a glance of this search found its message (the glance).
    std::int32_t row_ = 0;
    std::int32_t eighths_ = 0;
    std::uint8_t ahead_ = kMostAhead;
    Found found_ = Found::nothing;
    bool is_falling_ = false;
    bool is_polling_ = true;
    // True in a short poll phase that measures again.
    bool is_measuring_again_ = false;

    [[nodiscard]] static constexpr std::int64_t larger_(std::int64_t left, std::int64_t right) noexcept {
        return left < right ? right : left;
    }
    [[nodiscard]] static constexpr std::int64_t smaller_(std::int64_t left, std::int64_t right) noexcept {
        return left < right ? left : right;
    }
    // The time of a count of multiplies, at most kLongestWait, and the count of a time that is
    // not negative.  Each value is in the range of both types, so the bits stay the same.
    [[nodiscard]] static constexpr std::int64_t scaled_(WorkSteps steps) noexcept {
        std::uint64_t const most = kLongestWait.raw();
        return ::foundation::core::wrapping_narrow<std::int64_t>(steps.raw() < most ? steps.raw() : most) * kOne;
    }
    [[nodiscard]] static constexpr WorkSteps steps_of_(std::int64_t time) noexcept {
        return WorkSteps{::foundation::core::wrapping_narrow<std::uint64_t>(time / kOne)};
    }

    // The looks that fit into the time, at most kMostAhead (the looks ahead).
    [[nodiscard]] constexpr std::uint8_t looks_in_(std::int64_t time) const noexcept {
        std::int64_t const looks = smaller_(larger_(time, 0) / distance_, kMostAhead);
        return ::foundation::core::wrapping_narrow<std::uint8_t>(looks);
    }

    constexpr void end_the_search_() noexcept {
        row_ = 0;
        eighths_ = 0;
        is_falling_ = false;
    }
    constexpr void begin_polls_(std::int32_t messages) noexcept {
        phase_ = messages;
        left_ = messages;
        blocks_ = 0;
        is_polling_ = true;
        end_the_search_();
    }
    // The looks go on where they were, or a trial begins (the polls and looks).
    constexpr void begin_looks_() noexcept {
        left_ = kBlock;
        looked_ = 0;
        is_polling_ = false;
        if (is_measuring_again_) {
            is_measuring_again_ = false;
            return;
        }
        distance_ = smaller_(larger_(polled_.spread() / 2, kFirstDistance), kMostDistance);
        start_ = polled_.mean() - distance_ * kLooks / 2;
        ahead_ = looks_in_(kLeastLine);
    }

    // Compares the mean time of a block of looks with that of the polls.  A side with no
    // arrival of the polls has nothing to compare, so it goes on with the looks.
    [[gnu::cold, gnu::noinline]] constexpr void weigh_() noexcept {
        std::int64_t const gain = polled_.is_empty() ? kMostAhead * distance_ : polled_.mean() - looked_ / kBlock;
        looked_ = 0;
        left_ = kBlock;
        if (gain < polled_.spread() / 8) {
            most_blocks_ = kFirstBlocks;
            polled_ = PolledArrivals{};
            begin_polls_(phase_ < kLongestPhase ? 2 * phase_ : kLongestPhase);
            return;
        }
        ahead_ = looks_in_(kMostAhead * distance_ <= kLeastLine ? kLeastLine : gain);
        ++blocks_;
        if (blocks_ != most_blocks_) return;
        most_blocks_ = most_blocks_ < kMostBlocks ? 2 * most_blocks_ : kMostBlocks;
        polled_.measure_again();
        is_measuring_again_ = true;
        begin_polls_(kFirstPhase);
    }
    constexpr void add_look_(std::int64_t time) noexcept {
        looked_ += time;
        if (--left_ == 0) [[unlikely]]
            weigh_();
    }

    constexpr void learn_look_() noexcept {
        std::int64_t const time = start_ + found_at_ * distance_;
        if (found_at_ == 0) start_ -= distance_ / 32;
        if (found_at_ > 1) start_ += distance_ / 64;
        distance_ = larger_(kLeastDistance, distance_ - distance_ / 128);
        row_ = found_at_ == 0 ? row_ + 1 : 0;
        if (row_ == kRowOfHits) [[unlikely]] {
            row_ = 0;
            eighths_ = 4;
        }
        add_look_(time);
    }
    [[gnu::noinline]] constexpr void learn_poll_() noexcept {
        bool const is_at_the_start = phase_ - left_ < kStartOfPhase;
        ++polled_messages_;
        if (found_ == Found::by_poll && !is_at_the_start) polled_.add(found_at_, kLeastDistance);
        if (--left_ == 0) begin_looks_();
    }

public:
    constexpr ArrivalGuess() noexcept = default;

    // Reads how the last receive found its message.  Each receive calls it one time, before it
    // asks for a time (the place of the learning).
    [[gnu::always_inline]] constexpr void learn() noexcept {
        if (found_ == Found::by_look) [[likely]] {
            learn_look_();
        } else if (found_ != Found::nothing) {
            learn_poll_();
        }
        found_ = Found::nothing;
    }

    // True when the next message comes by polls, and the messages that came by them so far.
    [[nodiscard]] constexpr bool is_polling() const noexcept { return is_polling_; }
    [[nodiscard]] constexpr std::uint64_t polled_messages() const noexcept { return polled_messages_; }

    // The multiplies from the last send to the first look, at most kLongestWait, and from look
    // to look.
    [[nodiscard]] constexpr WorkSteps start_after(WorkSteps known) const noexcept {
        return steps_of_(smaller_(larger_(start_ + scaled_(known), 0), scaled_(kLongestWait)));
    }
    [[nodiscard]] constexpr WorkSteps distance() const noexcept { return steps_of_(distance_); }
    [[nodiscard]] constexpr std::size_t looks_ahead() const noexcept { return ahead_; }

    // The look at found the message.  It is less than LookCount, so the bits stay the same.
    [[gnu::always_inline]] constexpr void keep_look(std::size_t at) noexcept {
        found_ = Found::by_look;
        found_at_ = ::foundation::core::wrapping_narrow<std::int64_t>(at);
    }
    // The poll at the step found the message.  At the step 0 it waited already.
    [[gnu::always_inline]] constexpr void keep_poll(std::uint64_t step, WorkSteps known) noexcept {
        found_ = step == 0 ? Found::by_first_poll : Found::by_poll;
        found_at_ = scaled_(WorkSteps{step * kPollDistance.raw()}) - scaled_(known);
    }

    // True when a glance comes before the looks at the next message, and its time (the glance).
    // The known work stays whole, because it is no part of what the side learned.
    [[nodiscard]] constexpr bool has_glance() const noexcept { return eighths_ != 0 && start_ >= 2 * kLeastDistance; }
    [[nodiscard]] constexpr WorkSteps glance_after(WorkSteps known) const noexcept {
        return steps_of_(smaller_(start_ / 8 * eighths_ + scaled_(known), scaled_(kLongestWait)));
    }

    // The glance found the message, or it did not.  A message that is there proves that the
    // start is late, so the start falls to the glance.  The search then goes on.  The first
    // glance that finds nothing ends a search that found nothing before.
    constexpr void note_glance(bool is_there) noexcept {
        if (is_there) {
            start_ = start_ / 8 * eighths_;
            eighths_ = 4;
            is_falling_ = true;
        } else if (is_falling_ && eighths_ < 7) {
            eighths_ = eighths_ == 4 ? 6 : 7;
        } else {
            end_the_search_();
        }
    }

    // No look found the message, and it came soon after them.  It counts as one that came two
    // distances after the last look.
    constexpr void note_miss() noexcept {
        std::int64_t const time = start_ + (kLooks + 2) * distance_;
        end_the_search_();
        start_ += distance_ * 6 / 64;
        distance_ = smaller_(distance_ + distance_ / 8, kMostDistance);
        add_look_(time);
    }
};

}  // namespace fixy::concurrent::detail
