// The budget of the memory helper (fixy/os/ReturnBudget.h) over programs with a stated time.  No case reads a clock.
//
// The model
//   The memory of a program is a row of parts of 32 MiB, the bytes of one step of the purge.  A program takes a part,
//   uses it and gives it back at once.  A part that the helper returned faults each of its pages at the next take.
//   The free parts have two generations, as the free spans of foundation/alloc/Spans.h: a step returns one part of
//   the older generation, and a step that finds none makes the younger generation the older one.
//   The helper has its turns through run_turn, as in src/fixy/os/MemoryHelper.cpp, with a decay time of 2 s.
//
// The programs under the budget
//   - Steps of each length from 1 s to 120 s that use each part one time.  At no time did the faults take more than
//     one part in 1,000 of the CPU time so far.
//   - Steps that are shorter than the wait of a generation.  They pay nothing at all.
//   - One peak of 6 GiB before a program with little memory, and before one that takes nothing from the sources.  It
//     goes back in less than 100 minutes.
//   - A program that rests for an hour, with a thousandth of a CPU.  Its memory stays, and no heap hears of a flip.
//
// The whole generations
//   - A program that stops at each tenth of a second of a period.  It is at its floor in 6 s.
//   - A step that finds another purger, and one that is to end the helper.

#include <fixy/os/ReturnBudget.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/alloc/Purge.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace pages = ::fixy::pages;
using ::fixy::check::pass;
using ::foundation::alloc::FlipNews;
using pages::ReturnRule;
using pages::StepEnd;
using pages::TurnEnd;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// One tick of a program is a tenth of a second.
constexpr std::uint32_t kTicksOfDecay = 20;
constexpr std::uint32_t kTicksOfSecond = 10;
constexpr ::foundation::os::Nanoseconds kDecay{std::uint64_t{2000000000}};
constexpr std::uint64_t kTickNs = kDecay.raw() / kTicksOfDecay;
constexpr std::size_t kMostParts = 192;
constexpr std::uint64_t kPartNs = pages::ReturnBudget::kStepBytes.raw() / 4096 * pages::kFaultTime.raw();

enum class Part : std::uint8_t {
    // The program never took it.
    unmapped,
    young,
    older,
    returned,
};

// The parts of a program and its helper.
class Program final {
public:
    explicit Program(ReturnRule rule) noexcept : rule_{rule} {}

    // Takes a part and gives it back.
    void use(std::uint32_t number) noexcept {
        auto const place = ::fixy::Index<kMostParts>::check(number).expect("a program uses its own parts");
        Part const before = parts_.at(place);
        if (before == Part::returned) ++faulted_;
        if (before == Part::returned || before == Part::unmapped) ++resident_;
        parts_.set(place, Part::young);
    }

    // Uses one CPU for a tick.
    void work_a_tick() noexcept {
        cpu_ns_ += kTickNs;
        pass_a_tick();
    }

    // Lets a time pass in which the threads of the program sleep.
    void rest_for(std::uint32_t ticks) noexcept {
        for (std::uint32_t tick = 0; tick < ticks; ++tick) {
            // A program that sleeps still uses a thousandth of a CPU for its timers.
            cpu_ns_ += kTickNs / 1000;
            pass_a_tick();
        }
    }

    [[nodiscard]] std::size_t resident() const noexcept { return resident_; }
    [[nodiscard]] std::size_t faulted() const noexcept { return faulted_; }
    [[nodiscard]] std::uint32_t told_flips() const noexcept { return told_flips_; }
    // True when the faults took no more than the share of the budget of the CPU time so far.
    [[nodiscard]] bool is_in_budget() const noexcept { return faulted_ * kPartNs * pages::kBudgetShare <= cpu_ns_; }

private:
    // The end of a tick, with the turn of the helper that is due.
    void pass_a_tick() noexcept {
        if (--ticks_to_turn_ != 0) return;
        ::foundation::os::Nanoseconds const elapsed{pace_.decays() * kDecay.raw()};
        pace_.note(pages::run_turn(budget_, rule_, ::foundation::os::Nanoseconds{cpu_ns_}, elapsed,
                                   [this](FlipNews news) noexcept { return take_step(news); }));
        ticks_to_turn_ = pace_.decays() * kTicksOfDecay;
    }

    [[nodiscard]] pages::StepAnswer take_step(FlipNews news) noexcept {
        for (::fixy::Index<kMostParts> const place : ::fixy::IndexRange<kMostParts>{}) {
            if (parts_.at(place) != Part::older) continue;
            parts_.set(place, Part::returned);
            --resident_;
            return pages::StepAnswer{.returned = pages::ReturnBudget::kStepBytes, .end = StepEnd::carried};
        }
        for (::fixy::Index<kMostParts> const place : ::fixy::IndexRange<kMostParts>{}) {
            if (parts_.at(place) == Part::young) parts_.set(place, Part::older);
        }
        if (news == FlipNews::heaps_too) ++told_flips_;
        return pages::StepAnswer{.end = StepEnd::flipped};
    }

    ::fixy::FixedArray<Part, kMostParts> parts_{};
    pages::ReturnBudget budget_{};
    pages::TurnPace pace_{};
    ReturnRule rule_ = ReturnRule::by_budget;
    std::uint64_t cpu_ns_ = 0;
    std::size_t resident_ = 0;
    std::size_t faulted_ = 0;
    std::uint32_t ticks_to_turn_ = kTicksOfDecay;
    std::uint32_t told_flips_ = 0;
};

// One step of a program that uses each of the parts one time, spread over the ticks of the step.
void run_step(Program& program, std::uint32_t parts, std::uint32_t ticks) noexcept {
    std::uint32_t used = 0;
    for (std::uint32_t tick = 1; tick <= ticks; ++tick) {
        for (; used < parts * tick / ticks; ++used)
            program.use(used);
        program.work_a_tick();
    }
}

void no_program_pays_more_than_the_share() noexcept {
    constexpr std::uint32_t kParts = 60;
    std::size_t most_faulted = 0;
    for (std::uint32_t seconds = 1; seconds <= 120; ++seconds) {
        Program program{ReturnRule::by_budget};
        for (std::uint32_t step = 0; step < 2400 / seconds; ++step) {
            run_step(program, kParts, seconds * kTicksOfSecond);
            CRUCIBLE_TEST_ASSERT(kTest, program.is_in_budget());
        }
        // A generation waits 29 s before its first step.
        CRUCIBLE_TEST_ASSERT(kTest, seconds > 20 || program.faulted() == 0);
        most_faulted = ::fixy::max(most_faulted, program.faulted());
    }
    // The longest steps do lose memory, so the bound above is a real one.
    CRUCIBLE_TEST_ASSERT(kTest, most_faulted > 10);
    pass(kTest, "  no_program_pays_more_than_the_share: PASSED\n");
}

// The work after the peak uses the parts of the count, and zero parts for a program whose heaps live from their own
// chunks.
void one_peak_goes_back() noexcept {
    for (std::uint32_t const used : ::fixy::FixedArray<std::uint32_t, 2>{0U, 4U}) {
        Program program{ReturnRule::by_budget};
        for (std::uint32_t part = 0; part < kMostParts; ++part)
            program.use(part);
        for (std::uint32_t tick = 0; tick < 100 * 60 * kTicksOfSecond; ++tick) {
            if (used != 0) program.use(tick % used);
            program.work_a_tick();
        }
        CRUCIBLE_TEST_ASSERT(kTest, program.resident() == used && program.faulted() == 0);
    }
    pass(kTest, "  one_peak_goes_back: PASSED\n");
}

void resting_program_keeps_its_memory() noexcept {
    constexpr std::uint32_t kParts = 100;
    Program program{ReturnRule::by_budget};
    for (std::uint32_t step = 0; step < 60; ++step)
        run_step(program, kParts, 5 * kTicksOfSecond);
    program.rest_for(3600 * kTicksOfSecond);
    CRUCIBLE_TEST_ASSERT(kTest, program.resident() == kParts && program.told_flips() == 0);
    run_step(program, kParts, 5 * kTicksOfSecond);
    CRUCIBLE_TEST_ASSERT(kTest, program.faulted() == 0);
    pass(kTest, "  resting_program_keeps_its_memory: PASSED\n");
}

void whole_generations_bring_a_program_to_its_floor() noexcept {
    constexpr std::uint32_t kParts = 40;
    // The last use can come at each tick of a period.
    for (std::uint32_t last = 0; last < 2 * kTicksOfDecay; ++last) {
        Program program{ReturnRule::whole_generation};
        for (std::uint32_t tick = 0; tick < kParts + last; ++tick) {
            program.use(tick % kParts);
            program.work_a_tick();
        }
        std::uint32_t ticks = 0;
        for (; program.resident() != 0; ++ticks) {
            CRUCIBLE_TEST_ASSERT(kTest, ticks <= 6 * kTicksOfSecond && "the free memory must be back in 6 s");
            program.rest_for(1);
        }
        CRUCIBLE_TEST_ASSERT(kTest, program.told_flips() != 0);
    }
    pass(kTest, "  whole_generations_bring_a_program_to_its_floor: PASSED\n");
}

void turn_ends_with_its_step() noexcept {
    auto const answer = [](StepEnd end) noexcept {
        pages::ReturnBudget budget{};
        return pages::run_turn(budget, ReturnRule::whole_generation, kDecay, kDecay,
                               [end](FlipNews) noexcept { return pages::StepAnswer{.end = end}; });
    };
    CRUCIBLE_TEST_ASSERT(kTest, answer(StepEnd::flipped) == TurnEnd::returned_none);
    CRUCIBLE_TEST_ASSERT(kTest, answer(StepEnd::has_no_purger) == TurnEnd::returned_none);
    CRUCIBLE_TEST_ASSERT(kTest, answer(StepEnd::stops) == TurnEnd::stops);
    pass(kTest, "  turn_ends_with_its_step: PASSED\n");
}

}  // namespace

int main() {
    no_program_pays_more_than_the_share();
    one_peak_goes_back();
    resting_program_keeps_its_memory();
    whole_generations_bring_a_program_to_its_floor();
    turn_ends_with_its_step();
    pass(kTest, "test_return_budget: PASSED\n");
    return 0;
}
