#pragma once

// The budget of the memory helper: how much free memory goes back to the kernel while the program works.
//
//   ReturnRule                    what the helper does in a turn: the setting of the program decides
//   ReturnBudget                  the budget.  It reads no clock and calls no kernel
//     look(cpu_time, elapsed)     starts a turn, and is false for a program that rested since the last one
//     pays_for_a_step()           true when the credit pays for one more step
//     note_returned(bytes)        a step gave memory back
//     note_flip()                 the generations changed places
//   run_turn(budget, rule, cpu_time, elapsed, step)
//                                 one turn of the helper over a step of the purge
//   TurnPace                      the sleep before the next turn
//
// Price
//   Memory that goes back costs the program 3.6 us for each page of 4 KiB that it takes again: 2.9 us for the fault,
//   and the rest for the call of the helper, which stops a thread of the program or lets its other threads wait.
//   That is the time in a virtual machine with nested page tables, on an EPYC 9754 with Linux 7.2.  A page that
//   nobody takes again costs only the call.  A host with no virtual machine needs less, and a huge page costs a
//   twentieth for the same bytes.  kFaultTime states the longest time.  So on each other host the price is too high,
//   and the helper returns less memory there and not more.  No program measures its host.
//
// Budget
//   The faults of the returned memory can take one part in kBudgetShare of the time in which the program works, also
//   when the program takes each page again.  So each turn adds that part of its CPU time to the credit, for one CPU
//   at most, and each step takes the price of its pages out before anybody knows if they come back.  That is about
//   1.1 MiB in a second for a program that never waits.
//   A peak that nobody needs again goes back slowly then, and no program pays more than its share.
//   A program that works for a long time can save the price of two steps and no more.  The last step of a generation
//   can return chunks beside its spans, and it leaves a debt.  The next steps wait until the time paid it.
//
// Age
//   A flip costs the price of a step too.  So the older generation waits about 30 s before its first step, and a
//   program whose steps are shorter takes its memory out of it before.  No thread of the program hears of such a flip
//   (FlipNews of foundation/alloc/Purge.h), because each heap would then walk its chunks and call the kernel.
//
// Work
//   A program rests while all of its threads together use less than one part in kRestShare of one CPU.  Such a turn
//   adds no credit and returns nothing.  So a program that rests finds its memory as it left it, however long it
//   rests.  A take or a give is no sign of work here, because a heap can live from its own chunks for a long time.

#include <foundation/Linear.h>
#include <foundation/alloc/Purge.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace fixy::pages {

// The part of the time of a working program that the faults of its returned memory can take: one in so many.
inline constexpr std::uint64_t kBudgetShare = 1000;
// The part of one CPU below which a program rests: one in so many.
inline constexpr std::uint64_t kRestShare = 16;
// The time that a page of 4 KiB costs when the program takes it again (the price).
inline constexpr ::foundation::os::Nanoseconds kFaultTime{std::uint64_t{3600}};

// What the helper returns in a turn.
enum class ReturnRule : std::uint8_t {
    // One whole generation in each turn, and each heap hears of the flip.
    whole_generation,
    // The steps that the budget pays for.
    by_budget,
};

// The budget of one process.  The helpers of a process that follow each other share it, so no start of a helper gives
// a new credit.  The helper that runs is its one writer.
class ReturnBudget final {
public:
    // Starts a turn.  The CPU time is the one of each thread of the process since its start, and elapsed is the time
    // since the last turn.
    [[nodiscard]] constexpr bool look(::foundation::os::Nanoseconds cpu_time,
                                      ::foundation::os::Nanoseconds elapsed) noexcept {
        ::foundation::os::Nanoseconds const worked = ::foundation::core::saturating_sub(cpu_time, cpu_time_);
        cpu_time_ = cpu_time;
        if (worked.raw() < elapsed.raw() / kRestShare) return false;
        std::uint64_t const paid = ::foundation::core::min(worked.raw(), elapsed.raw()) / kBudgetShare;
        credit_ns_ = ::foundation::core::min(2 * price_of_(kStepBytes), credit_ns_ + signed_of_(paid));
        return true;
    }

    [[nodiscard]] constexpr bool pays_for_a_step() const noexcept { return credit_ns_ >= price_of_(kStepBytes); }

    constexpr void note_returned(::foundation::core::ByteCount bytes) noexcept { credit_ns_ -= price_of_(bytes); }
    constexpr void note_flip() noexcept { credit_ns_ -= price_of_(kStepBytes); }

    // The most bytes of spans that one step of the purge returns.  The last step of a generation can return as many
    // bytes of chunks beside them.  The check file compares it with the steps of the allocator.
    static constexpr ::foundation::core::ByteCount kStepBytes{std::size_t{32} << 20};

private:
    // Each time here is far less than 2^63 ns.
    [[nodiscard]] static constexpr std::int64_t signed_of_(std::uint64_t nanoseconds) noexcept {
        return ::foundation::core::wrapping_narrow<std::int64_t>(nanoseconds);
    }
    [[nodiscard]] static constexpr std::int64_t price_of_(::foundation::core::ByteCount bytes) noexcept {
        return signed_of_(bytes.raw() / 4096 * kFaultTime.raw());
    }

    ::foundation::os::Nanoseconds cpu_time_{std::uint64_t{0}};
    // Less than zero for a debt.
    std::int64_t credit_ns_ = 0;
};

// How one step of the purge ended.
enum class StepEnd : std::uint8_t {
    // The older generation can have more to return.
    carried,
    // The generations changed places, so this turn has no more step.
    flipped,
    // Another purger of the host lives and does the work.
    has_no_purger,
    // The helper is to end.
    stops,
};

struct StepAnswer final {
    ::foundation::core::ByteCount returned{std::size_t{0}};
    StepEnd end = StepEnd::carried;
};

// How a turn of the helper ended.
enum class TurnEnd : std::uint8_t {
    returned_memory,
    returned_none,
    // The helper is to end.
    stops,
};

// The sleep before the next turn: one decay time, or two after kIdleTurns turns that returned nothing.
class TurnPace final {
public:
    [[nodiscard]] constexpr std::uint32_t decays() const noexcept { return idle_turns_ < kIdleTurns ? 1 : 2; }
    constexpr void note(TurnEnd end) noexcept {
        idle_turns_ = end == TurnEnd::returned_none ? ::foundation::core::min(kIdleTurns, idle_turns_ + 1) : 0;
    }

private:
    static constexpr std::uint32_t kIdleTurns = 2;
    std::uint32_t idle_turns_ = 0;
};

// One turn of the helper after a sleep of the elapsed time.  A step takes the news of its flip and gives a
// StepAnswer.  The turn ends at the flip, or when the budget pays for no more.
template <class Step>
    requires ::foundation::linear::LentNothrowCallTo<StepAnswer, Step const&, ::foundation::alloc::FlipNews>
[[nodiscard]] constexpr TurnEnd run_turn(ReturnBudget& budget, ReturnRule rule, ::foundation::os::Nanoseconds cpu_time,
                                         ::foundation::os::Nanoseconds elapsed, Step const& step) noexcept {
    using ::foundation::alloc::FlipNews;
    bool const is_by_budget = rule == ReturnRule::by_budget;
    TurnEnd end = TurnEnd::returned_none;
    if (is_by_budget && !budget.look(cpu_time, elapsed)) return end;
    while (!is_by_budget || budget.pays_for_a_step()) {
        StepAnswer const answer =
            ::foundation::linear::call_lent(step, is_by_budget ? FlipNews::sources_only : FlipNews::heaps_too);
        if (answer.end == StepEnd::stops) return TurnEnd::stops;
        if (answer.end == StepEnd::has_no_purger) return TurnEnd::returned_none;
        if (answer.returned.raw() != 0) end = TurnEnd::returned_memory;
        if (is_by_budget) budget.note_returned(answer.returned);
        if (answer.end == StepEnd::carried) continue;
        if (is_by_budget) budget.note_flip();
        break;
    }
    return end;
}

}  // namespace fixy::pages
