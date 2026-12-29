// The turns of foundation/alloc/SegmentTurns.h with one thread: the segment that a turn gets,
// the steps of the keeper, and a kernel that refuses.  The search of
// test/model/test_model_segment_turns.cpp runs the threads.

#include <foundation/alloc/SegmentTurns.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::core::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

namespace alloc = ::foundation::alloc;

// The turns of the test: four live ones in a type of ten segments.
using Turns = alloc::SegmentTurns<10>;
using Segment = Turns::Segment;

[[nodiscard]] alloc::LiveTurns live_turns(std::uint64_t count) noexcept {
    return ::foundation::core::mint_power_of_two<alloc::LiveTurnsTag>(count).expect("the count is a power of two");
}

// One step of the keeper whose kernel answers does_answer.  The segment of the call, or no
// value when the step called nothing.
struct Step {
    bool is_done = false;
    ::fixy::Option<std::size_t> segment{};
};
[[nodiscard]] Step provide(Turns& turns, std::size_t lead, bool does_answer = true) noexcept {
    std::size_t called = 0;
    std::uint32_t calls = 0;
    const bool is_done = turns.provide_one(lead, [&called, &calls, does_answer](Segment segment) noexcept {
        called = segment.raw();
        ++calls;
        return does_answer;
    });
    CRUCIBLE_TEST_ASSERT(kTest, calls <= 1 && "a step of the keeper makes one call of the kernel at most");
    return {.is_done = is_done, .segment = calls == 0 ? ::fixy::none : ::fixy::some(called)};
}
[[nodiscard]] Step give_back(Turns& turns, std::size_t keep, bool does_answer = true) noexcept {
    std::size_t called = 0;
    std::uint32_t calls = 0;
    const bool is_done = turns.give_back_one(keep, [&called, &calls, does_answer](Segment segment) noexcept {
        called = segment.raw();
        ++calls;
        return does_answer;
    });
    CRUCIBLE_TEST_ASSERT(kTest, calls <= 1 && "a step of the keeper makes one call of the kernel at most");
    return {.is_done = is_done, .segment = calls == 0 ? ::fixy::none : ::fixy::some(called)};
}

void test_a_small_buffer_uses_its_low_segments_again() {
    Turns turns{kAlloc, live_turns(4)};
    CRUCIBLE_TEST_ASSERT(kTest, turns.segment_count() == 6 && turns.ready_count() == 0);
    // Each turn ends before the next one starts, so one segment holds them all.
    for (std::uint64_t turn = 0; turn < 40; ++turn) {
        const Turns::Entered entered = turns.enter(turn);
        CRUCIBLE_TEST_ASSERT(kTest, entered.segment.raw() == 0 && entered.has_pages == (turn != 0));
        CRUCIBLE_TEST_ASSERT(kTest, turns.segment_of(turn) == entered.segment);
        turns.leave(turn);
    }
    CRUCIBLE_TEST_ASSERT(kTest, turns.ready_count() == 1);
    ::fixy::check::pass(kTest, "  a small buffer uses one segment again and again: PASSED\n");
}

void test_live_turns_have_segments_of_their_own() {
    Turns turns{kAlloc, live_turns(4)};
    // Four live turns at each time, for some laps of the table.
    for (std::uint64_t turn = 0; turn < 50; ++turn) {
        if (turn >= 4) turns.leave(turn - 4);
        static_cast<void>(turns.enter(turn));
        for (std::uint64_t first = turn < 3 ? 0 : turn - 3; first <= turn; ++first) {
            for (std::uint64_t second = first + 1; second <= turn; ++second)
                CRUCIBLE_TEST_ASSERT(kTest, turns.segment_of(first) != turns.segment_of(second));
        }
    }
    ::fixy::check::pass(kTest, "  live turns have segments of their own: PASSED\n");
}

void test_the_keeper_holds_a_lead() {
    Turns turns{kAlloc, live_turns(4)};
    // The lowest cold segments get pages first, up to the lead and no more.
    CRUCIBLE_TEST_ASSERT(kTest, provide(turns, 2).segment == ::fixy::some(std::size_t{0}));
    CRUCIBLE_TEST_ASSERT(kTest, provide(turns, 2).segment == ::fixy::some(std::size_t{1}));
    CRUCIBLE_TEST_ASSERT(kTest, !provide(turns, 2).is_done && turns.ready_count() == 2);
    // The writer takes the segments with pages first.
    CRUCIBLE_TEST_ASSERT(kTest, turns.enter(0).has_pages && turns.enter(1).has_pages && !turns.enter(2).has_pages);
    CRUCIBLE_TEST_ASSERT(kTest, turns.segment_of(2).raw() == 2);
    // A lead past the free segments fills each of them, and then no step finds work.
    for (std::uint32_t step = 0; step < 3; ++step)
        CRUCIBLE_TEST_ASSERT(kTest, provide(turns, 10).is_done);
    CRUCIBLE_TEST_ASSERT(kTest, provide(turns, 10).segment.is_none() && turns.ready_count() == 3);
    ::fixy::check::pass(kTest, "  the keeper holds a lead of ready segments: PASSED\n");
}

void test_the_keeper_gives_the_high_segments_back() {
    Turns turns{kAlloc, live_turns(4)};
    for (std::uint64_t turn = 0; turn < 4; ++turn)
        static_cast<void>(turns.enter(turn));
    for (std::uint64_t turn = 0; turn < 4; ++turn)
        turns.leave(turn);
    CRUCIBLE_TEST_ASSERT(kTest, turns.ready_count() == 4);
    for (const std::size_t expected : ::fixy::FixedArray<std::size_t, 3>{3, 2, 1})
        CRUCIBLE_TEST_ASSERT(kTest, give_back(turns, 1).segment == ::fixy::some(expected));
    CRUCIBLE_TEST_ASSERT(kTest, give_back(turns, 1).segment.is_none() && turns.ready_count() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, give_back(turns, 0).is_done && turns.ready_count() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, !give_back(turns, 0).is_done);
    // A segment that went back has no pages at its next turn.
    CRUCIBLE_TEST_ASSERT(kTest, !turns.enter(4).has_pages);
    ::fixy::check::pass(kTest, "  the keeper gives the high segments back: PASSED\n");
}

// The segment of a turn that the writer did not fill can lack pages, so it is not ready.  The
// next turn takes a ready one, and a fill makes the other one ready.
void test_an_unfilled_turn_gives_no_ready_segment() {
    Turns turns{kAlloc, live_turns(4)};
    CRUCIBLE_TEST_ASSERT(kTest, !turns.enter(0).has_pages && !turns.enter(1).has_pages);
    turns.leave(0);
    turns.leave_unfilled(1);
    CRUCIBLE_TEST_ASSERT(kTest, turns.ready_count() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, turns.enter(2).has_pages && !turns.enter(3).has_pages);
    CRUCIBLE_TEST_ASSERT(kTest, turns.segment_of(2).raw() == 0 && turns.segment_of(3).raw() == 1);
    turns.leave_unfilled(3);
    CRUCIBLE_TEST_ASSERT(kTest, provide(turns, 1).segment == ::fixy::some(std::size_t{1}));
    ::fixy::check::pass(kTest, "  an unfilled turn gives no ready segment: PASSED\n");
}

// A segment stays in its set when the kernel refuses, so no refusal loses one.
void test_a_refusal_loses_no_segment() {
    Turns turns{kAlloc, live_turns(4)};
    for (std::uint32_t step = 0; step < 20; ++step) {
        const Step refused = provide(turns, 1, false);
        CRUCIBLE_TEST_ASSERT(kTest, !refused.is_done && refused.segment == ::fixy::some(std::size_t{0}));
    }
    CRUCIBLE_TEST_ASSERT(kTest, turns.ready_count() == 0 && provide(turns, 1).is_done);
    for (std::uint32_t step = 0; step < 20; ++step)
        CRUCIBLE_TEST_ASSERT(kTest, !give_back(turns, 0, false).is_done && turns.ready_count() == 1);
    // Each of the six segments still takes a turn, and no two turns take one segment.
    ::fixy::FixedArray<bool, 10> seen{};
    for (std::uint64_t turn = 0; turn < 6; ++turn) {
        const Segment segment = turns.enter(turn).segment;
        CRUCIBLE_TEST_ASSERT(kTest, !seen.at(segment));
        seen.set(segment, true);
    }
    ::fixy::check::pass(kTest, "  a refusal of the kernel loses no segment: PASSED\n");
}

void test_the_type_bounds_the_live_turns() {
    static_assert(alloc::SegmentTurns<10>::kMostLive == 8);
    const Turns most{kAlloc, live_turns(8)};
    CRUCIBLE_TEST_ASSERT(kTest, most.segment_count() == 10);
    ::fixy::check::expect_dies(
        kTest, [] noexcept { const Turns past{kAlloc, live_turns(16)}; },
        ::fixy::TextView{"foundation: fatal invariant failed: live.value() <= kMostLive"});
    ::fixy::check::pass(kTest, "  the type bounds the live turns: PASSED\n");
}

}  // namespace

int main() {
    test_the_type_bounds_the_live_turns();
    test_a_small_buffer_uses_its_low_segments_again();
    test_live_turns_have_segments_of_their_own();
    test_the_keeper_holds_a_lead();
    test_the_keeper_gives_the_high_segments_back();
    test_an_unfilled_turn_gives_no_ready_segment();
    test_a_refusal_loses_no_segment();
    ::fixy::check::pass(kTest, "test_alloc_segment_turns: all tests passed\n");
    return 0;
}
