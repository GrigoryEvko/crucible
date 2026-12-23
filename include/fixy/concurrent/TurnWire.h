#pragma once

// A wire between two threads that speak in turn: the asker sends, the answerer reads it and
// sends its answer, and so on.  At most one message is under way, so the wire has no count
// of items, no tail and no full state.
//
//   wire.open_asker(proof), wire.open_answerer(proof)    the position of each side
//   wire.ask_proven(proof, own, item)                    the send of the asker
//   wire.answer_proven(proof, own, item)                 the send of the answerer
//   wire.try_hear_answer_proven(proof, own, known)       the receive of the asker
//   wire.try_hear_question_proven(proof, own, known)     the receive of the answerer
//
// Looks at chosen times
//   A side that polls one line takes that line away from the sender with each poll, and
//   the store of the message then waits for one trip more.  A message of this wire lies in
//   a poll place and in some look places (foundation/core/TurnLines.h).  The receive asks
//   for one look place after the other, a small distance apart, and waits for no result.  A
//   look that comes too early costs only its own place.  So the message arrives after one
//   trip of a line, and not after two.
//
// Time with no clock
//   A look starts at the end of a chain of multiplies (foundation/core/WorkChain.h).  The
//   chain starts when the core knows the item that this side sent last.  The start of the
//   looks and their distance are counts of multiplies that the side learns (ArrivalGuess).
//   After a hit of the first look the looks start earlier, and after a hit of a late look
//   they start later.  A hit makes the distance a little smaller, and a miss makes it larger.
//
// Glance
//   A hit of the first look tells that the message was there, and not since when.  So steady
//   answers that become much faster would leave the start late: it falls only by a part of the
//   distance for each message.  After kRowOfHits such hits in a row, the side reads the poll
//   place one time at half of its start.  If the message is there, the start falls to that
//   time, and the next message gets a glance too.  If it is not there, nothing changes.  A
//   glance costs at most one trip more, for one message of kRowOfHits.
//   bench/bench_dialog.cpp has a row for this.  Steady work of 2000 multiplies on each side
//   ended at once.  Inside one L3 group a trip then took 150 ns at the messages 300 to 1000,
//   and its usual 86 ns after them.  With no glance it took 2500 ns there, and 540 ns still at
//   the messages 3000 to 12000.  When such work starts at once, a side learns it in less than
//   100 messages.  With steady work a trip took the same time with and without the glance,
//   within 2 %.
//
// Poll phase
//   When the distance passes its limit, the answers come at times that differ too much for
//   the looks.  The side then polls the poll place for some messages.  Each step of that
//   poll waits for a chain of kPollDistance multiplies, so the count of the steps gives the
//   arrival.  The limit is a part of the least arrival of the last poll phase.  A message
//   that already waits at the first poll, as the first question often does, came at an
//   unknown time, so it counts for no arrival.  When each message of a phase waited, the side
//   looks at once.  A side needs no fact of the host: no length of a pause and no length of a
//   trip.  Each failed try of the looks makes the next poll phase twice as long, up to
//   kLongestPhase messages.  So a wire whose answers never come at a steady time costs what a
//   poll costs.
//
// Poll phase that stays
//   Between two L3 groups a side can stay in the poll phase although the looks are faster.  One
//   message that comes at an unusually early time is the least arrival of its whole phase.
//   The limit is then so small that the next looks pass it at once, and the next phase is
//   longer.  In such a run a side polled for 30000 to 40000 of 44000 messages.  On an EPYC 9754
//   a trip then took 305 ns in place of 239 with no work, 484 ns in place of 378 at 0 to 99
//   multiplies, and 802 ns in place of 689 at 0 to 299.
//
// Known work
//   A side can know how much work its question costs the other side, such as from a cost
//   function in the type of the handler.  It gives that count of multiplies with the
//   receive, and it then learns only the time of the trip.  A wrong count costs time.  It
//   never changes a value.  A look saves a part of one trip, so it is worth nothing after a
//   long work.  With more than kMostKnownWork multiplies, a receive reads the poll place one
//   time, and the side learns nothing from that message.
//
// Time of a trip
//   The estimate of a trip is two loads of a line that the other core wrote, and the work of
//   both sides.  Inside one L3 group of an EPYC 9754, a trip with known work of 0 to 39, 99,
//   299 or 999 multiplies took from 7 % less to 3 % more than the estimate.  With no work it
//   took from the estimate to 8 % more, because the load moves by 10 % with the start of the
//   program.  With unknown work a trip took 21 to 38 % less than with a poll at 0 to 39 and 0
//   to 99 multiplies, and at most 1.3 % more at 0 to 299 and 0 to 999.  Between two L3 groups
//   it took 27 to 51 % less than with a poll up to 0 to 299 multiplies.
//
// Waits
//   A receive looks for a bounded time and gives no value when no message came.  The chain
//   before its first look has at most kMostKnownWork multiplies, about 3 us, and a row of
//   polls has the same length.  The looks after the chain take at most a third more.  Each
//   later call for the same message reads the poll place one time.  So the caller waits as it
//   waits on each other channel: with the spin budget and the park of its wait engine.
//
// Same values on each run
//   What a side learned decides only when it looks.  It lives in the position of the side,
//   no other thread reads it, and no door gives it to a caller.  So the items and their
//   order are the same on each run.
//
// Positions
//   The position of a side lives in the end that holds the side, as in
//   fixy/concurrent/SpscRing.h.  A wire serves one dialog: each side opens one time, before
//   the first message.  The position knows whose turn it is, and a send or a receive out of
//   turn ends the process.  A move leaves a position that has no turn, so each step with it
//   ends the process too.  A session proves the turns at compile time
//   (fixy/session/Turns.h).
//
// Size
//   For items of at most 56 bytes, each direction has 17 places of 128 bytes.  So a wire
//   takes 4352 bytes of addresses and 34 lines, 2176 bytes, of the first cache of each side.
//   The two directions take different halves of their places, so these lines spread over
//   all sets of that cache.  A send makes nine stores of the item and nine of its turn.
//
// Place of the code
//   A send of an item of at most 56 bytes stands in its caller, with 57 instructions for 8
//   bytes and 142 for 56 bytes.  A larger item needs more stores, 271 instructions for 120
//   bytes, so its send is a check of the turn and a call.  With 72 and 120 bytes, a trip with
//   the call took 4 % less to 6 % more time than a trip with the send in place.  A receive is
//   a check of the turn and a call too.  In place, its looks take 399 instructions at each
//   site, and 16 sites would fill most of the first instruction cache.  A side that hears
//   nearly always waits for a line, so the call hides in that wait.  A trip with the call took
//   2.5 ns more when no side worked, and 2 to 4 % less with 0 to 39 multiplies of work.
//
// Many wires
//   A thread that goes through many wires in a loop takes them from a WireRow
//   (fixy/concurrent/WireRow.h).  In a plain array the constant step from wire to wire
//   starts the prefetcher of the core, and its requests hold back the stores of a message.
//   A cache of 512 lines holds 15 wires.  So a wire has no default constructor, and no
//   array of wires compiles.  A program builds one wire alone from single_wire.

#include <fixy/concurrent/RingValue.h>

#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Index.h>
#include <foundation/core/Region.h>
#include <foundation/core/TurnLines.h>
#include <foundation/core/WorkChain.h>
#include <foundation/diag/RowHash.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

// The claim that the wire makes and that no lattice grades (fixy/concurrent/SpscRing.h).
namespace fixy::row_discipline {
struct turn_wire;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// The roles of the two sides of a wire of turns.
struct TurnAskerRole final {};
struct TurnAnswererRole final {};

// The argument of the constructor of a wire (the many wires).  An array gives none.
struct SingleWire final {};
inline constexpr SingleWire single_wire{};

namespace detail {

using ::foundation::core::WorkSteps;

// The multiplies of one step of the poll of a poll phase, and the steps of one receive, at
// most.
inline constexpr WorkSteps kPollDistance{std::uint64_t{8}};
inline constexpr std::uint64_t kMostPolls = 400;
// The multiplies of a row of polls, and of the chain before the first look, at most (the
// waits).
inline constexpr WorkSteps kLongestWait{kMostPolls * kPollDistance.raw()};

// When a side looks for the next message (time with no clock).  The times are counts of
// multiplies from the last send of the side, in parts of 1 / kOne.  LookCount is the count
// of the look places of a message.  Each function is O(1).
template <std::size_t LookCount>
class[[= ::foundation::transfer::not_shareable{}]] ArrivalGuess final {
    static constexpr std::int64_t kOne = 256;
    static constexpr std::int64_t kLeastDistance = 8 * kOne;
    // Looks that stand further apart find a message later than a poll does.
    static constexpr std::int64_t kMostDistance = 128 * kOne;
    static constexpr std::int32_t kFirstPhase = 16;
    static constexpr std::int32_t kLongestPhase = 4096;
    // The hits of the first look in a row before a glance.
    static constexpr std::int32_t kRowOfHits = 64;
    static constexpr std::int64_t kLooks = static_cast<std::int64_t>(LookCount);

    std::int64_t start_ = 0;
    std::int64_t distance_ = 0;
    // The arrivals that the poll phase measured: their mean, the least one and their count.
    std::int64_t mean_ = 0;
    std::int64_t least_ = 0;
    std::int32_t measured_ = 0;
    std::int32_t polls_left_ = kFirstPhase;
    std::int32_t phase_ = kFirstPhase;
    // The hits of the first look in a row, the place of the next glance in eighths of the start,
    // or 0 for no glance, and whether a glance of this search found its message (the glance).
    std::int32_t row_ = 0;
    std::int32_t eighths_ = 0;
    bool is_falling_ = false;

    constexpr void end_the_search_() noexcept {
        row_ = 0;
        eighths_ = 0;
        is_falling_ = false;
    }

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

public:
    constexpr ArrivalGuess() noexcept = default;

    // True in a poll phase.
    [[nodiscard]] constexpr bool is_polling() const noexcept { return polls_left_ > 0; }

    // The multiplies from the last send to the first look, at most kLongestWait, and from look
    // to look.
    [[nodiscard]] constexpr WorkSteps start_after(WorkSteps known) const noexcept {
        return steps_of_(smaller_(larger_(start_ + scaled_(known), 0), scaled_(kLongestWait)));
    }
    [[nodiscard]] constexpr WorkSteps distance() const noexcept { return steps_of_(distance_); }

    // A message of a poll phase came at the step of the poll.  At the step 0 it waited
    // already, so it measures no arrival.
    constexpr void note_poll(std::uint64_t step, WorkSteps known) noexcept {
        if (step != 0) {
            std::int64_t const arrival = scaled_(WorkSteps{step * kPollDistance.raw()}) - scaled_(known);
            least_ = measured_ == 0 ? arrival : smaller_(least_, arrival);
            mean_ = measured_ == 0 ? arrival : mean_ + (arrival - mean_) / (measured_ < 4 ? 2 : 8);
            ++measured_;
        }
        if (--polls_left_ != 0) return;
        // Each message waited, so the side looks at once, with the least limit.
        if (measured_ == 0) {
            least_ = 0;
            mean_ = 0;
        }
        distance_ = kLeastDistance * 3 / 2;
        start_ = mean_ - distance_ * kLooks / 2;
    }

    // The look at found the message.
    constexpr void note_hit(std::size_t at) noexcept {
        if (at == 0) start_ -= distance_ / 32;
        if (at > 1) start_ += distance_ / 64;
        distance_ = larger_(kLeastDistance, distance_ - distance_ / 128);
        row_ = at == 0 ? row_ + 1 : 0;
        if (row_ == kRowOfHits) [[unlikely]] {
            row_ = 0;
            eighths_ = 4;
        }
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

    // No look found the message, and it came soon after them.
    constexpr void note_miss() noexcept {
        end_the_search_();
        start_ += distance_ * 6 / 64;
        distance_ += distance_ / 8;
        if (distance_ <= smaller_(larger_(2 * kLeastDistance, least_ / 4), kMostDistance)) return;
        phase_ = phase_ < kLongestPhase ? phase_ * 2 : kLongestPhase;
        polls_left_ = phase_;
        measured_ = 0;
    }
};

// The words of an item in one word, which the core knows when it knows each of them.  It
// starts a chain, so its value has no meaning.  Complexity: linear in the bytes of T.
template <class T>
[[nodiscard, gnu::always_inline]] inline std::uint64_t fold_words_(T const& item) noexcept {
    if constexpr (std::is_empty_v<T>) {
        static_cast<void>(item);
        return 0;
    } else {
        auto const* const bytes =
            static_cast<unsigned char const*>(static_cast<void const*>(__builtin_addressof(item)));
        constexpr std::size_t whole = sizeof(T) / 8 * 8;
        std::uint64_t folded = 0;
#pragma GCC unroll 16
        for (std::size_t at = 0; at < whole; at += 8)
            folded ^= ::foundation::core::detail::load_copy_word_<8>(bytes + at);
        if constexpr ((sizeof(T) & 4) != 0) folded ^= ::foundation::core::detail::load_copy_word_<4>(bytes + whole);
        if constexpr ((sizeof(T) & 2) != 0)
            folded ^= ::foundation::core::detail::load_copy_word_<2>(bytes + whole + (sizeof(T) & 4));
        if constexpr ((sizeof(T) & 1) != 0)
            folded ^= ::foundation::core::detail::load_copy_word_<1>(bytes + sizeof(T) - 1);
        return folded;
    }
}

}  // namespace detail

// Question is the item of the asker, and Answer the item of the answerer.  Owner is a class,
// the one maker of the proofs of the two sides.
template <RingValue Question, RingValue Answer, class Owner>
    requires std::is_class_v<Owner>
class TurnWire : public ::foundation::Pinned<TurnWire<Question, Answer, Owner>> {
public:
    using question_type = Question;
    using answer_type = Answer;
    using owner_type = Owner;
    using row_discipline = ::fixy::row_discipline::turn_wire;
    using row_payload = ::foundation::diag::row_payloads<Question, Answer>;
    using asker_proof = ::foundation::SoleWriterProof<Owner, TurnAskerRole>;
    using answerer_proof = ::foundation::SoleWriterProof<Owner, TurnAnswererRole>;
    // The most messages under way in each direction.
    static constexpr std::size_t channel_capacity = 1;

    // The most work that a receive waits out before its first look (the known work).
    static constexpr ::foundation::core::WorkSteps kMostKnownWork = detail::kLongestWait;

private:
    // The test of a look comes after the start of this many later looks, so the tests hold
    // back no look.
    static constexpr std::size_t kLooksBefore = 3;
    // The calls after a missed look at which the message still counts as one that the looks
    // nearly met.  A later message comes from a side that lost its core, or after a long work,
    // and it teaches nothing.
    static constexpr std::uint32_t kNearTries = 100;
    // The largest item that stands in one line with its turn.
    static constexpr std::size_t kMostBytesInPlace = 56;

    // The two directions take different halves of their places, so one dialog spreads over all
    // sets of the first cache.
    using QuestionLines = ::foundation::core::TurnLines<Question, ::foundation::core::TurnHalf::first>;
    using AnswerLines = ::foundation::core::TurnLines<Answer, ::foundation::core::TurnHalf::second>;
    using TurnCount = ::foundation::core::TurnCount;
    using WorkChain = ::foundation::core::WorkChain;

    QuestionLines questions_{};
    AnswerLines answers_{};

public:
    // The position of the side that hears the messages of Heard.  A caller holds one, and only
    // the wire makes one.
    template <class Heard, class Role>
    class [[nodiscard]][[= ::foundation::transfer::not_shareable{}]] Position final {
        using Guess = detail::ArrivalGuess<Heard::has_looks ? Heard::look_count : 1>;

        TurnCount sent_{};
        TurnCount heard_{};
        // The words of the last item that this side sent.  The chain of the next looks starts
        // with them.
        std::uint64_t last_words_ = 0;
        Guess guess_{};
        // The calls of the receive for the message that this side waits for.  From kNearTries
        // on, that message teaches nothing.
        std::uint32_t tries_ = 0;

        Position() noexcept = default;
        friend class TurnWire;

    public:
        Position(Position const&) = delete("a wire of turns has one side of each role, and a copy of its position is a "
                                           "second");
        Position& operator=(Position const&) = delete("a wire of turns has one side of each role, and a copy of its "
                                                      "position is a second");
        // The source keeps two counts that differ by two.  In each turn of a side its counts
        // are equal or differ by one, so each step with the source ends the process.
        Position(Position&& from) noexcept
            : sent_{from.sent_},
              heard_{from.heard_},
              last_words_{from.last_words_},
              guess_{from.guess_},
              tries_{from.tries_} {
            from.sent_ = from.heard_.next().next();
        }
        Position& operator=(Position&&) = delete("a position belongs to one wire for its life");
        ~Position() = default;
    };

    using AskerPosition = Position<AnswerLines, TurnAskerRole>;
    using AnswererPosition = Position<QuestionLines, TurnAnswererRole>;

    TurnWire() = delete("the wires of one thread stand in a WireRow of fixy/concurrent/WireRow.h: the constant step of "
                        "an array starts the prefetcher of the core, and a trip on 16 wires then takes 290 ns in "
                        "place of 170.  Build one wire alone with TurnWire{fixy::concurrent::single_wire}");
    explicit TurnWire(SingleWire) noexcept {}

    // The position of a side before the first message (the positions).
    [[nodiscard]] AskerPosition open_asker(asker_proof const& /*proof*/) const noexcept { return AskerPosition{}; }
    [[nodiscard]] AnswererPosition open_answerer(answerer_proof const& /*proof*/) const noexcept {
        return AnswererPosition{};
    }

    // The question of the asker.  It has heard the answer to each question before.
    CRUCIBLE_HOT void ask_proven(asker_proof const& /*proof*/, AskerPosition& own, Question const& item) noexcept {
        CRUCIBLE_PRE(own.sent_ == own.heard_);
        send_(questions_, own, item);
    }
    // The answer of the answerer to the question that it heard last.
    CRUCIBLE_HOT void answer_proven(answerer_proof const& /*proof*/, AnswererPosition& own,
                                    Answer const& item) noexcept {
        CRUCIBLE_PRE(own.sent_.next() == own.heard_);
        send_(answers_, own, item);
    }

    // The answer to the last question, or no value when none came in the time of one call
    // (the waits).  known is the work of the answerer for that question (the known work).
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<Answer>
    try_hear_answer_proven(asker_proof const& /*proof*/, AskerPosition& own,
                           ::foundation::core::WorkSteps known = ::foundation::core::kNoWork) const noexcept {
        CRUCIBLE_PRE(own.sent_ == own.heard_.next());
        return hear_(answers_, own, known);
    }
    // The next question, or no value when none came in the time of one call.
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<Question>
    try_hear_question_proven(answerer_proof const& /*proof*/, AnswererPosition& own,
                             ::foundation::core::WorkSteps known = ::foundation::core::kNoWork) const noexcept {
        CRUCIBLE_PRE(own.sent_ == own.heard_);
        return hear_(questions_, own, known);
    }

private:
    // The send of a side: in place for an item of one line, and one function for each larger
    // item (the place of the code).
    template <class Lines, class Side>
    [[gnu::always_inline]] static void send_(Lines& lines, Side& own, typename Lines::value_type const& item) noexcept {
        if constexpr (sizeof(item) <= kMostBytesInPlace) {
            write_(lines, own, item);
        } else {
            write_by_call_(lines, own, item);
        }
    }
    template <class Lines, class Side>
    [[gnu::hot, gnu::noinline]] static void write_by_call_(Lines& lines, Side& own,
                                                           typename Lines::value_type const& item) noexcept {
        write_(lines, own, item);
    }

    // Writes the next message of a side, and asks for the lines of the message after it.
    template <class Lines, class Side>
    [[gnu::always_inline]] static void write_(Lines& lines, Side& own,
                                              typename Lines::value_type const& item) noexcept {
        TurnCount const turn = own.sent_.next();
        own.sent_ = turn;
        own.last_words_ = detail::fold_words_(item);
        lines.publish(turn, item);
        lines.own_ahead(turn.next());
    }

    // One call of a receive.  The first call for a message runs its looks or a row of polls,
    // and each later one reads the poll place one time.  It is a call for each pair of a lines
    // type and a side, and not a part of its caller (the place of the code).
    template <class Lines, class Side>
    [[nodiscard, gnu::hot, gnu::noinline]] static ::foundation::core::Option<typename Lines::value_type>
    hear_(Lines const& lines, Side& own, ::foundation::core::WorkSteps known) noexcept {
        if (known.raw() > kMostKnownWork.raw()) [[unlikely]]
            own.tries_ = kNearTries;
        if (own.tries_ != 0) [[unlikely]]
            return hear_late_(lines, own, known);
        TurnCount const turn = own.heard_.next();
        ::foundation::core::Option<typename Lines::value_type> item = ::foundation::core::none;
        if constexpr (Lines::has_looks) {
            if (!own.guess_.is_polling()) [[likely]] {
                item = look_(lines, own, turn, known);
            } else {
                item = poll_by_chain_(lines, own, turn, known);
            }
        } else {
            item = poll_by_chain_(lines, own, turn, known);
        }
        if (item.is_some()) [[likely]] {
            own.heard_ = turn;
        } else {
            own.tries_ = 1;
        }
        return item;
    }

    // The looks at one message, each at its time (the looks at chosen times).
    template <class Lines, class Side>
    [[nodiscard, gnu::always_inline]] static ::foundation::core::Option<typename Lines::value_type>
    look_(Lines const& lines, Side& own, TurnCount turn, ::foundation::core::WorkSteps known) noexcept {
        using LookIndex = typename Lines::LookIndex;
        constexpr std::size_t looks = Lines::look_count;
        if (own.guess_.has_glance()) [[unlikely]] {
            auto item = glance_(lines, own, turn, known);
            if (item.is_some()) return item;
        }
        ::foundation::core::WorkSteps const distance = own.guess_.distance();
        WorkChain chain = WorkChain::after(own.last_words_);
        chain.wait(own.guess_.start_after(known));
        // The chain at the time of each look.  The test of a look waits for the same end, so it
        // starts no look of its own.
        WorkChain ends[looks]{};
#pragma GCC unroll 16
        for (std::size_t step = 0; step < looks + kLooksBefore; ++step) {
            if (step < looks) {
                ends[step] = chain;
                lines.ask(turn, chain.hold(LookIndex::mask(step)));
                chain.wait(distance);
            }
            if (step >= kLooksBefore) {
                std::size_t const at = step - kLooksBefore;
                auto item = lines.look(turn, ends[at].hold(LookIndex::mask(at)));
                if (item.is_some()) {
                    own.guess_.note_hit(at);
                    return item;
                }
            }
        }
        return ::foundation::core::none;
    }

    // One read of the poll place before the looks (the glance).  It is rare, so it is a call.
    template <class Lines, class Side>
    [[nodiscard, gnu::noinline]] static ::foundation::core::Option<typename Lines::value_type>
    glance_(Lines const& lines, Side& own, TurnCount turn, ::foundation::core::WorkSteps known) noexcept {
        WorkChain chain = WorkChain::after(own.last_words_);
        chain.wait(own.guess_.glance_after(known));
        auto item = lines.poll_after(turn, chain);
        own.guess_.note_glance(item.is_some());
        return item;
    }

    // A row of polls whose steps have a known length (the poll phase).
    template <class Lines, class Side>
    [[nodiscard, gnu::always_inline]] static ::foundation::core::Option<typename Lines::value_type>
    poll_by_chain_(Lines const& lines, Side& own, TurnCount turn, ::foundation::core::WorkSteps known) noexcept {
        WorkChain chain = WorkChain::after(own.last_words_);
        for (std::uint64_t step = 0; step < detail::kMostPolls; ++step) {
            auto item = lines.poll_after(turn, chain);
            if (item.is_some()) {
                if constexpr (Lines::has_looks) own.guess_.note_poll(step, known);
                return item;
            }
            chain.wait(detail::kPollDistance);
        }
        return ::foundation::core::none;
    }

    // A later call for a message that the first call did not find.
    template <class Lines, class Side>
    [[nodiscard, gnu::always_inline]] static ::foundation::core::Option<typename Lines::value_type>
    hear_late_(Lines const& lines, Side& own, ::foundation::core::WorkSteps known) noexcept {
        TurnCount const turn = own.heard_.next();
        auto item = lines.poll(turn);
        if (item.is_none()) {
            if (own.tries_ < kNearTries) ++own.tries_;
            return item;
        }
        if constexpr (Lines::has_looks) {
            if (own.tries_ < kNearTries) {
                if (own.guess_.is_polling()) {
                    own.guess_.note_poll(detail::kMostPolls, known);
                } else {
                    own.guess_.note_miss();
                }
            }
        }
        own.heard_ = turn;
        own.tries_ = 0;
        return item;
    }
};

}  // namespace fixy::concurrent
