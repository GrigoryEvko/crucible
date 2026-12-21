// The merge of session event logs (merge_session_logs of
// fixy/session/EventLog.h) plays a loser tree over the logs.  The test builds
// 1, 8 and 224 logs of random length with steps from Philox, with ties of
// steps inside a log and across the logs, and with empty logs.  The merge of
// the tree gives the same bits as a scan that takes the first least head for
// each event, the oracle of the order.  Then the variadic form gives the bits
// of the form of a View.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/session/EventLog.h>

#include <foundation/core/Philox.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>

namespace test_session_event_log_merge {

namespace {

namespace s = ::fixy::session;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using Prefix = s::SessionEventLog::events_type;

[[nodiscard]] constexpr ::foundation::effects::Alloc test_alloc() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

// The fixed key of the Philox stream of the test.
constexpr std::uint64_t kSeed = 0x5EED108700000001ULL;

// One word of the stream at a place.
[[nodiscard]] std::uint32_t word_at(std::uint64_t place) noexcept {
    ::foundation::core::Philox4x32::Counter const block = ::foundation::core::Philox4x32::generate(place, kSeed);
    return block.at(::fixy::index<0>());
}

// The scan form of the merge, the oracle of the order: for each event, the
// first log whose head has the least step.  Complexity: O(n * k).
[[nodiscard]] ::fixy::HeapArray<s::SessionEvent> scan_merge(::fixy::View<Prefix const> logs) noexcept {
    std::size_t total = 0;
    for (Prefix const& log : logs)
        total += log.size();
    ::fixy::HeapArray<std::size_t> next = ::fixy::mint_heap_array(
        test_alloc(), ::fixy::HeapCount<std::size_t>::expect_fits(logs.size(), "the count of the test fits a layout"),
        std::size_t{0});
    ::fixy::HeapArray<s::SessionEvent> events = ::fixy::mint_heap_array(
        test_alloc(), ::fixy::HeapCount<s::SessionEvent>::expect_fits(total, "the count of the test fits a layout"),
        s::SessionEvent::close(s::no_role, s::no_role));
    for (std::size_t place = 0; place < total; ++place) {
        std::size_t chosen = logs.size();
        s::StepId least{std::uint64_t{0}};
        for (std::size_t index = 0; index < logs.size(); ++index) {
            Prefix const& log = *logs.get(index).expect("a log of the scan");
            std::size_t const at = *next.get(index).expect("a head of the scan");
            if (at == log.size()) continue;
            s::StepId const step = log.get(at).expect("a head with an event")->step_id();
            if (chosen == logs.size() || s::StepIdLess{}(step, least)) {
                chosen = index;
                least = step;
            }
        }
        std::size_t const at = *next.get(chosen).expect("the chosen head");
        events.set(place, *logs.get(chosen).expect("the chosen log")->get(at).expect("the chosen event"));
        next.set(chosen, at + 1);
    }
    return events;
}

// Writes count random events to a log: each step goes up by 0, 1 or 2 from a
// first step of 1 to 4, so a log holds ties, and two logs share steps.  The
// order of an event names its log and its place, so each event differs.
void fill_log(s::SessionEventLog& log, std::size_t log_place, std::size_t count) noexcept {
    s::SessionEventWriter writer = s::mint_session_event_writer(test_alloc(), log);
    std::uint64_t step = 1 + (word_at(log_place << 20U) % 4U);
    for (std::size_t event = 0; event < count; ++event) {
        writer.record(s::SessionEvent::cipher_event(s::SessionOp::StorePending, s::StepId{step},
                                                    s::StateHash{std::uint64_t{log_place}},
                                                    s::CipherEventOrder{(std::uint64_t{log_place} << 32U) | event}));
        step += word_at((log_place << 20U) + event + 1) % 3U;
    }
}

// Builds log_count logs, each of at most max_events events, merges them by
// the tree and by the scan, and compares the bits of each event.
void check_tree_against_scan(std::size_t log_count, std::size_t max_events) {
    ::fixy::HeapArray<s::SessionEventLog> logs = ::fixy::mint_heap_array_with<s::SessionEventLog>(
        test_alloc(),
        ::fixy::HeapCount<s::SessionEventLog>::expect_fits(log_count, "the count of the test fits a layout"),
        [](std::size_t place) noexcept { return s::SessionEventLog{s::SessionTagId{place + 1}}; });
    std::size_t total = 0;
    for (std::size_t place = 0; place < log_count; ++place) {
        // One log in eight is empty.
        std::size_t const count = (place % 8 == 7) ? 0 : word_at((place << 20U) + 0xFFFFFU) % (max_events + 1);
        total += count;
        logs.with_element(
            place, [place, count](s::SessionEventLog& log) noexcept { fill_log(log, place, count); },
            [] noexcept { ::fixy::fatal("a place of a log lies below the count of the logs"); });
    }
    ::fixy::HeapArray<Prefix> const prefixes = ::fixy::mint_heap_array_with<Prefix>(
        test_alloc(), ::fixy::HeapCount<Prefix>::expect_fits(log_count, "the count of the test fits a layout"),
        [&logs](std::size_t place) noexcept { return logs.get(place).expect("a log of the test")->events(); });
    ::fixy::HeapArray<s::SessionEvent> const tree = s::merge_session_logs(test_alloc(), prefixes.view());
    ::fixy::HeapArray<s::SessionEvent> const scan = scan_merge(prefixes.view());
    CRUCIBLE_TEST_ASSERT(kTest, tree.size() == total && scan.size() == total);
    for (std::size_t place = 0; place < total; ++place) {
        CRUCIBLE_TEST_ASSERT(kTest, tree.get(place).expect("an event of the tree")->encode()
                                        == scan.get(place).expect("an event of the scan")->encode());
    }
}

// The variadic form reads the prefixes of its arguments in their order, and
// gives the bits of the form of a View.  Equal steps keep the order of the
// arguments.
void check_variadic_form() {
    s::SessionEventLog first{s::SessionTagId{1}};
    s::SessionEventLog second{s::SessionTagId{2}};
    s::SessionEventLog third{s::SessionTagId{3}};
    fill_log(first, 0, 40);
    fill_log(second, 1, 40);
    fill_log(third, 2, 40);
    ::fixy::HeapArray<s::SessionEvent> const merged = s::merge_session_logs(test_alloc(), first, second, third);
    ::fixy::FixedArray<Prefix, 3> const prefixes{first.events(), second.events(), third.events()};
    ::fixy::HeapArray<s::SessionEvent> const scan = scan_merge(prefixes.view());
    CRUCIBLE_TEST_ASSERT(kTest, merged.size() == 120 && scan.size() == 120);
    for (std::size_t place = 0; place < merged.size(); ++place) {
        s::SessionEvent const& event = *merged.get(place).expect("an event of the merge");
        CRUCIBLE_TEST_ASSERT(kTest, event.encode() == scan.get(place).expect("an event of the scan")->encode());
        if (place > 0) {
            s::SessionEvent const& before = *merged.get(place - 1).expect("the event before");
            bool const is_tie = event.step_id() == before.step_id();
            CRUCIBLE_TEST_ASSERT(kTest, !s::StepIdLess{}(event.step_id(), before.step_id()));
            CRUCIBLE_TEST_ASSERT(kTest, !is_tie || before.session().raw() <= event.session().raw());
        }
    }
}

// A merge of no event gives an empty sequence.
void check_empty_logs() {
    s::SessionEventLog empty_first;
    s::SessionEventLog empty_second;
    CRUCIBLE_TEST_ASSERT(kTest, s::merge_session_logs(test_alloc(), empty_first, empty_second).size() == 0);
    ::fixy::View<Prefix const> const none{};
    CRUCIBLE_TEST_ASSERT(kTest, s::merge_session_logs(test_alloc(), none).size() == 0);
}

}  // namespace

}  // namespace test_session_event_log_merge

int main() {
    using namespace test_session_event_log_merge;
    check_tree_against_scan(1, 200);
    check_tree_against_scan(8, 200);
    check_tree_against_scan(224, 64);
    check_variadic_form();
    check_empty_logs();
    ::fixy::check::pass(kTest, "test_session_event_log_merge: OK\n");
    return 0;
}
