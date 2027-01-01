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
[[nodiscard]] Step provide(Turns& turns, std::size_t lead, bool does_answer = true, std::uint64_t from = 0) noexcept {
    std::size_t called = 0;
    std::uint32_t calls = 0;
    const auto fill = [&called, &calls, does_answer](Segment segment) noexcept {
        called = segment.raw();
        ++calls;
        return does_answer;
    };
    const bool is_done = turns.provide_one(lead, fill, from);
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

// In turn, each segment with pages rests until the writer took all others.  The hint names the segment
// that the next enter takes.
void test_the_segments_go_in_turn() {
    alloc::SegmentTurns<10, alloc::TakeOrder::in_turn> turns{kAlloc, live_turns(4)};
    const auto fill = [](Segment) noexcept { return true; };
    for (std::uint32_t step = 0; step < 3; ++step)
        CRUCIBLE_TEST_ASSERT(kTest, turns.provide_one(3, fill));
    CRUCIBLE_TEST_ASSERT(kTest, turns.ready_count() == 3);
    std::size_t before = turns.enter(0).segment.raw();
    turns.leave(0);
    for (std::uint64_t turn = 1; turn < 40; ++turn) {
        const std::size_t hint = turns.prepare_enter(turn).expect("a ready segment").raw();
        const auto entered = turns.enter(turn);
        CRUCIBLE_TEST_ASSERT(kTest, entered.has_pages && entered.segment.raw() == (before + 1) % 3);
        CRUCIBLE_TEST_ASSERT(kTest, hint == entered.segment.raw() && turns.segment_of(turn) == entered.segment);
        before = entered.segment.raw();
        turns.leave(turn);
    }
    // Both orders keep the same count of segments with pages.
    CRUCIBLE_TEST_ASSERT(kTest, turns.ready_count() == 3);
    // A writer that holds the other segments finds the one before the start of its search.
    static_cast<void>(turns.enter(40));
    static_cast<void>(turns.enter(41));
    turns.leave(40);
    CRUCIBLE_TEST_ASSERT(kTest, turns.enter(42).has_pages && turns.enter(43).segment == turns.segment_of(40));
    ::fixy::check::pass(kTest, "  the segments go in turn: PASSED\n");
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

// The keeper can start its steps at a later segment.  With no cold segment from there on, or with a
// position past the last segment, a step takes the lowest one of all.
void test_a_step_starts_at_its_position() {
    Turns turns{kAlloc, live_turns(4)};
    for (const std::size_t expected : ::fixy::FixedArray<std::size_t, 3>{4, 5, 0})
        CRUCIBLE_TEST_ASSERT(kTest, provide(turns, 10, true, 4).segment == ::fixy::some(expected));
    CRUCIBLE_TEST_ASSERT(kTest, provide(turns, 10, true, 100).segment == ::fixy::some(std::size_t{1}));
    CRUCIBLE_TEST_ASSERT(kTest, turns.ready_count() == 4);
    ::fixy::check::pass(kTest, "  a step of the keeper starts at its position: PASSED\n");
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

// A buffer with four late segments after the six provided ones.  The keeper gives pages to no late
// segment.  A turn takes a ready segment, then a late one, and a provided one without pages last.  A
// late segment that a turn filled is ready like each other one.
void test_a_turn_without_pages_takes_a_late_segment() {
    Turns turns{kAlloc, live_turns(4), 4};
    CRUCIBLE_TEST_ASSERT(kTest, turns.segment_count() == 10 && Turns::provided_for(4) == 6);
    CRUCIBLE_TEST_ASSERT(kTest, provide(turns, 1).segment == ::fixy::some(std::size_t{0}));
    for (const std::size_t expected : ::fixy::FixedArray<std::size_t, 4>{0, 6, 7, 8}) {
        const Turns::Entered entered = turns.enter(expected == 0 ? 0 : expected - 5);
        CRUCIBLE_TEST_ASSERT(kTest, entered.segment.raw() == expected && entered.has_pages == (expected == 0));
    }
    for (std::uint32_t step = 0; step < 5; ++step)
        CRUCIBLE_TEST_ASSERT(kTest, provide(turns, 10).is_done);
    CRUCIBLE_TEST_ASSERT(kTest, !provide(turns, 10).is_done && turns.ready_count() == 5);
    for (std::uint64_t turn = 0; turn < 4; ++turn)
        turns.leave(turn);
    CRUCIBLE_TEST_ASSERT(kTest, turns.ready_count() == 9);
    // Segment 9 is cold.  A give-back by its name takes a ready segment and no cold one.
    CRUCIBLE_TEST_ASSERT(kTest,
                         turns.highest_ready() == ::fixy::some(Segment::check(8).expect("an index of the buffer")));
    std::uint32_t calls = 0;
    const auto give = [&calls](Segment) noexcept {
        ++calls;
        return true;
    };
    const Segment middle = Segment::check(3).expect("an index of the buffer");
    CRUCIBLE_TEST_ASSERT(kTest, turns.give_back(middle, give) && calls == 1 && turns.ready_count() == 8);
    CRUCIBLE_TEST_ASSERT(kTest, !turns.give_back(middle, give) && calls == 1);
    ::fixy::check::pass(kTest, "  a turn without pages takes a late segment: PASSED\n");
}

// The give-back of a range calls one time for the whole range.  With a live segment in the range, it
// calls nothing.  A refusal and a live segment leave each other one in its set.
void test_a_range_goes_back_whole_or_not() {
    Turns turns{kAlloc, live_turns(4), 4};
    for (std::uint32_t step = 0; step < 4; ++step)
        CRUCIBLE_TEST_ASSERT(kTest, provide(turns, 4).is_done);
    std::uint32_t calls = 0;
    const auto give = [&turns, &calls](std::uint64_t first, std::uint64_t end, bool does_answer) noexcept {
        return turns.give_back_range(first, end, [&calls, does_answer]() noexcept {
            ++calls;
            return does_answer;
        });
    };
    // Segments 0 to 3 are ready, and segments 4 and 5 are cold.
    CRUCIBLE_TEST_ASSERT(kTest, !give(2, 6, false) && calls == 1 && turns.ready_count() == 4);
    CRUCIBLE_TEST_ASSERT(kTest,
                         turns.highest_ready() == ::fixy::some(Segment::check(3).expect("an index of the buffer")));
    CRUCIBLE_TEST_ASSERT(kTest, give(2, 6, true) && calls == 2 && turns.ready_count() == 2);
    static_cast<void>(turns.enter(0));
    CRUCIBLE_TEST_ASSERT(kTest, !give(0, 3, true) && calls == 2 && turns.ready_count() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, turns.enter(1).segment.raw() == 1 && turns.enter(2).segment.raw() == 6);
    ::fixy::check::pass(kTest, "  a range goes back whole or not: PASSED\n");
}

// The cold segments of a range get the call, one after the other.  A ready segment and the segment
// of a live turn do not, and each cold one stays cold.
void test_the_keeper_empties_the_cold_segments() {
    Turns turns{kAlloc, live_turns(4)};
    CRUCIBLE_TEST_ASSERT(kTest, provide(turns, 1).is_done && provide(turns, 2).is_done);
    static_cast<void>(turns.enter(0));
    const auto called_from = [&turns](std::uint64_t first, std::uint64_t end) noexcept {
        std::uint64_t called = 0;
        turns.give_back_cold(first, end, [&called](Segment segment) noexcept {
            called = called * 10 + segment.raw() + 1;
            return true;
        });
        return called;
    };
    // Segment 0 is live and segment 1 is ready.
    CRUCIBLE_TEST_ASSERT(kTest, called_from(0, 100) == 3456 && called_from(3, 5) == 45 && called_from(4, 4) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, turns.ready_count() == 1 && turns.enter(1).segment.raw() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, !turns.enter(2).has_pages);
    ::fixy::check::pass(kTest, "  the keeper empties the cold segments: PASSED\n");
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
    test_the_segments_go_in_turn();
    test_live_turns_have_segments_of_their_own();
    test_the_keeper_holds_a_lead();
    test_a_step_starts_at_its_position();
    test_the_keeper_gives_the_high_segments_back();
    test_a_turn_without_pages_takes_a_late_segment();
    test_a_range_goes_back_whole_or_not();
    test_the_keeper_empties_the_cold_segments();
    test_an_unfilled_turn_gives_no_ready_segment();
    test_a_refusal_loses_no_segment();
    ::fixy::check::pass(kTest, "test_alloc_segment_turns: all tests passed\n");
    return 0;
}
