// The rows of the traced forwards (vessel/torch/trace_book.h), in a process with no Python
// interpreter.  The reader of names calls CPython between two steps of a trace, and other code
// can start and end traces there.  Each test does such steps between the steps of one trace.
//
//   - A trace that starts hears no name and misses none.  A trace that runs hears each name
//     of its thread, in the order of the numbers.
//   - The end of a trace that starts, by other code, leaves its next step with no row, also
//     when a new trace has the same place.  The failed start ends no other trace.
//   - A trace whose function runs hears nothing more, and the end of it inside of the function
//     leaves the mark of a new trace at the same place alone.
//   - A miss counts for each trace that runs, and for no trace that starts.  A class with no
//     reader is a miss, and only a trace that starts gives it one.
//   - A full book gives no row, and a free place serves again.

#include "../vessel/torch/trace_book.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

using crucible::vessel::name_reader::ClosedTrace;
using crucible::vessel::name_reader::end_each;
using crucible::vessel::name_reader::EndedTraces;
using crucible::vessel::name_reader::kMaxTraces;
using crucible::vessel::name_reader::kNoTrace;
using crucible::vessel::name_reader::start_trace;
using crucible::vessel::name_reader::tell_each;
using crucible::vessel::name_reader::TraceBook;
using crucible::vessel::name_reader::TraceKey;
using crucible::vessel::name_reader::TraceName;
using crucible::vessel::name_reader::TraceNumber;
using crucible::vessel::name_reader::TraceThread;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

inline constexpr TraceThread kHere{7};
inline constexpr TraceThread kThere{8};

// A trace that starts, and one that runs.
TraceName open_row(TraceBook& book, uint64_t key, TraceThread thread = kHere) {
    return book.open(TraceKey{key}, thread).expect("the book has a free place");
}
TraceName run_row(TraceBook& book, uint64_t key, TraceThread thread = kHere) {
    const TraceName trace = open_row(book, key, thread);
    CRUCIBLE_FATAL_INVARIANT(book.run(trace));
    return trace;
}

// The object that the reader gives to the walk of a name.
struct Told {
    TraceName trace{};
};

// The digits of the places that hear a name, the first one first, and 9 in front of them.
uint64_t hear_name(TraceBook& book, TraceThread thread) {
    uint64_t heard = 9;
    const bool is_told = tell_each(
        [&book, thread](TraceNumber after) noexcept {
            return book.start_tell(thread, after).map([](TraceName trace) noexcept { return Told{trace}; });
        },
        [&book, &heard, thread](Told const& told) noexcept {
            heard = heard * 10 + told.trace.place.raw();
            // The function of the trace reads a tensor itself.
            return book.start_tell(thread, kNoTrace).is_none();
        },
        [&book](Told const& told) noexcept { return book.end_tell(told.trace); });
    CRUCIBLE_FATAL_INVARIANT(is_told);
    return heard;
}

void test_start_hears_nothing(TestRunnerCtx const& test) {
    TraceBook book{};
    CRUCIBLE_TEST_ASSERT(test, book.is_empty());
    const TraceName first = open_row(book, 1);
    CRUCIBLE_TEST_ASSERT(test, !book.is_empty() && book.is_starting(first));
    CRUCIBLE_TEST_ASSERT(test, hear_name(book, kHere) == 9);
    CRUCIBLE_TEST_ASSERT(test, book.run(first) && !book.is_starting(first) && !book.run(first));
    static_cast<void>(run_row(book, 2, kThere));
    static_cast<void>(run_row(book, 3));
    CRUCIBLE_TEST_ASSERT(test, hear_name(book, kHere) == 902);
    CRUCIBLE_TEST_ASSERT(test, hear_name(book, kThere) == 91);
    // The place 0 serves again, and its new trace has the largest number.
    CRUCIBLE_TEST_ASSERT(test, book.close(first).is_some() && book.close(first).is_none());
    static_cast<void>(run_row(book, 4));
    CRUCIBLE_TEST_ASSERT(test, hear_name(book, kHere) == 920);
    pass(test, "  test_start_hears_nothing: PASSED\n");
}

// A start whose row other code closes at the first class.  reopen starts a new trace there.
template <class Reopen>
bool start_with_an_end_inside(TraceBook& book, Reopen&& reopen, uint32_t& drops) {
    return start_trace([&book]() noexcept { return book.open(TraceKey{1}, kHere); },
                       [&book, &reopen, &drops](TraceName trace) {
                           CRUCIBLE_FATAL_INVARIANT(book.close_key(TraceKey{1}).is_some());
                           reopen(book);
                           // The step that would write the class must not run.
                           return book.hold_class(trace, false, [&drops]() noexcept { drops += 1000; });
                       },
                       [&book](TraceName trace) noexcept { return book.run(trace); },
                       [&book, &drops](TraceName trace) noexcept {
                           const bool has_row = book.close(trace).is_some();
                           drops += has_row ? 100U : 1U;
                           return has_row;
                       });
}

void test_end_inside_of_a_start(TestRunnerCtx const& test) {
    TraceBook book{};
    uint32_t drops = 0;
    CRUCIBLE_TEST_ASSERT(test, !start_with_an_end_inside(book, [](TraceBook&) noexcept {}, drops));
    CRUCIBLE_TEST_ASSERT(test, drops == 1 && book.is_empty());
    // The new trace takes the place of the ended one, and the failed start leaves it alone.
    CRUCIBLE_TEST_ASSERT(test,
                         !start_with_an_end_inside(
                             book, [](TraceBook& other) noexcept { static_cast<void>(run_row(other, 5)); }, drops));
    CRUCIBLE_TEST_ASSERT(test, drops == 2 && hear_name(book, kHere) == 90);
    // A start that fails by itself ends its own row alone.
    const bool has_started = start_trace([&book]() noexcept { return book.open(TraceKey{6}, kHere); },
                                         [](TraceName) noexcept { return false; },
                                         [&book](TraceName trace) noexcept { return book.run(trace); },
                                         [&book](TraceName trace) noexcept { return book.close(trace).is_some(); });
    CRUCIBLE_TEST_ASSERT(test, !has_started && hear_name(book, kHere) == 90);
    CRUCIBLE_TEST_ASSERT(test, book.close_key(TraceKey{6}).is_none() && book.close_key(TraceKey{5}).is_some());
    CRUCIBLE_TEST_ASSERT(test, book.is_empty());
    pass(test, "  test_end_inside_of_a_start: PASSED\n");
}

void test_end_inside_of_a_tell(TestRunnerCtx const& test) {
    TraceBook book{};
    const TraceName first = run_row(book, 1);
    const TraceName told = book.start_tell(kHere, kNoTrace).expect("the trace hears");
    CRUCIBLE_TEST_ASSERT(test, told.number == first.number);
    CRUCIBLE_TEST_ASSERT(test, book.close(first).is_some());
    // A new trace of another thread takes the place, and its own function runs.
    const TraceName second = run_row(book, 2, kThere);
    CRUCIBLE_TEST_ASSERT(test, second.place == first.place && second.number > first.number);
    CRUCIBLE_TEST_ASSERT(test, book.start_tell(kThere, kNoTrace).is_some());
    CRUCIBLE_TEST_ASSERT(test, !book.end_tell(told));
    CRUCIBLE_TEST_ASSERT(test, book.start_tell(kThere, kNoTrace).is_none());
    CRUCIBLE_TEST_ASSERT(test, book.end_tell(second));
    CRUCIBLE_TEST_ASSERT(test, hear_name(book, kThere) == 90);
    pass(test, "  test_end_inside_of_a_tell: PASSED\n");
}

void test_misses(TestRunnerCtx const& test) {
    TraceBook book{};
    const TraceName before = run_row(book, 1);
    const TraceName starting = open_row(book, 2);
    CRUCIBLE_TEST_ASSERT(test, !book.note_look(false));
    CRUCIBLE_TEST_ASSERT(test, book.run(starting));
    const auto hears_each = [&book](TraceName trace) {
        return book.close(trace).expect("the trace has a row").has_heard_each;
    };
    CRUCIBLE_TEST_ASSERT(test, !hears_each(before));
    CRUCIBLE_TEST_ASSERT(test, hears_each(starting));
    // A trace that never ran heard nothing.
    CRUCIBLE_TEST_ASSERT(test, !hears_each(open_row(book, 3)));
    // A new row at the place of a trace with a miss starts with none, and a look that finds each
    // reader is no miss.
    const TraceName after = run_row(book, 4);
    CRUCIBLE_TEST_ASSERT(test, book.note_look(true) && hears_each(after));
    pass(test, "  test_misses: PASSED\n");
}

// A class with no reader gets one from a trace that starts, and each trace that runs missed it.
void test_late_class(TestRunnerCtx const& test) {
    TraceBook book{};
    uint32_t holds = 0;
    const auto hold = [&holds]() noexcept { ++holds; };
    const auto hears_each = [&book](TraceName trace) {
        return book.close(trace).expect("the trace has a row").has_heard_each;
    };
    const TraceName first = open_row(book, 1);
    CRUCIBLE_TEST_ASSERT(test, book.hold_class(first, false, hold) && holds == 1);
    CRUCIBLE_TEST_ASSERT(test, book.run(first) && !book.hold_class(first, false, hold) && holds == 1);
    const TraceName second = open_row(book, 2);
    CRUCIBLE_TEST_ASSERT(test, book.hold_class(second, true, hold) && holds == 1);
    CRUCIBLE_TEST_ASSERT(test, book.run(second) && hears_each(second));
    const TraceName third = open_row(book, 3);
    CRUCIBLE_TEST_ASSERT(test, book.hold_class(third, false, hold) && holds == 2);
    CRUCIBLE_TEST_ASSERT(test, book.run(third) && hears_each(third) && !hears_each(first));
    pass(test, "  test_late_class: PASSED\n");
}

void test_full_book(TestRunnerCtx const& test) {
    TraceBook book{};
    for (std::size_t count = 0; count < kMaxTraces; ++count)
        static_cast<void>(run_row(book, count));
    CRUCIBLE_TEST_ASSERT(test, book.open(TraceKey{99}, kHere).is_none());
    CRUCIBLE_TEST_ASSERT(test, hear_name(book, kHere) == 901234567);
    uint32_t ends = 0;
    const EndedTraces ended = end_each(
        [&book]() noexcept {
            return book.close_some().map([](ClosedTrace closed) noexcept {
                struct Ended {
                    ClosedTrace trace{};
                };
                return Ended{closed};
            });
        },
        [&book, &ends]() noexcept {
            ++ends;
            return book.is_empty();
        });
    CRUCIBLE_TEST_ASSERT(test, ended.has_ended && ended.has_heard_each && ends == kMaxTraces && book.is_empty());
    pass(test, "  test_full_book: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_start_hears_nothing(test);
    test_end_inside_of_a_start(test);
    test_end_inside_of_a_tell(test);
    test_misses(test);
    test_late_class(test);
    test_full_book(test);
    return 0;
}
