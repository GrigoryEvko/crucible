// The model checker gives the known answer for each litmus program.
//
// A litmus program is some threads of a few operations.  The memory model of
// C++20 says which outcomes it has.  The search runs each execution, so the set of
// the outcomes that it meets must be the set of the model: an outcome too few is
// an execution that the checker missed, and an outcome too many is an execution
// that no machine has.  Most programs have a second form with a weaker order,
// whose set holds the outcome that the first form forbids.
//
// The one difference from C++20 is load buffering (test/model/Memory.h).  Its
// program states the set of the checker, and the outcome that is missing.
//
// The run with planted defects
//   A checker that loses an execution keeps each test green, and the test then proves
//   less.  So a person who changes the checker runs
//
//     python3 utils/bin/loop heavy -j 8 -- python3 test/model/check_model_mutants.py build-tsan .
//
//   after a build of the preset tsan.  The script plants one defect at a time in a copy
//   of the checker, and at least one test of this directory must fail for each defect.
//   It takes about a minute, and no preset runs it.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/core/AtomicWord.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace word = ::foundation::core::detail;
using word::WordOrder;
using enum word::WordOrder;
using model::Cell;
using model::expect_failure;
using ::foundation::core::fence_seq_cst;

// A set of outcomes: one bit for each number below 64.
struct Outcomes final {
    std::uint64_t bits = 0;

    void meet(std::uint32_t outcome) noexcept { bits |= std::uint64_t{1} << outcome; }
};

template <class... Numbers>
[[nodiscard]] constexpr Outcomes only(Numbers... numbers) noexcept {
    return Outcomes{((std::uint64_t{1} << numbers) | ...)};
}
// Each outcome below count, without one of them.
[[nodiscard]] constexpr Outcomes each_below(std::uint32_t count, std::uint32_t missing) noexcept {
    return Outcomes{((std::uint64_t{1} << count) - 1) & ~(std::uint64_t{1} << missing)};
}
[[nodiscard]] constexpr Outcomes each_below(std::uint32_t count) noexcept {
    return Outcomes{(std::uint64_t{1} << count) - 1};
}

// The search of body meets exactly the outcomes of expected.
template <class Body>
void expect_outcomes(::fixy::TextView name, Outcomes expected, Body const& body) noexcept {
    Outcomes met{};
    model::Explored const explored =
        model::explore(name, model::Limits{}, [&met, &body](model::Run run) noexcept { met.meet(body(run)); });
    ::fixy::report(::fixy::Sink::Out, "  {}: {} executions, {} repeats, {} steps, outcomes {}\n", name,
                   explored.executions, explored.repeats, explored.steps, ::fixy::Hex<16>{met.bits});
    if (met.bits != expected.bits) {
        ::fixy::report(::fixy::Sink::Err, "  {}: the outcomes of the memory model are {}\n", name,
                       ::fixy::Hex<16>{expected.bits});
        ::fixy::fatal("a litmus program has the wrong outcomes");
    }
}

// Store buffering: each thread stores its cell and loads the other one.  Both can
// read the old value, unless a seq_cst fence stands between the two.
template <WordOrder Store, WordOrder Load, bool HasFence>
std::uint32_t run_store_buffering(model::Run run) noexcept {
    Cell x{};
    Cell y{};
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    run.threads(
        [&]() noexcept {
            x.store<Store>(1);
            if constexpr (HasFence) fence_seq_cst();
            first = y.load<Load>();
        },
        [&]() noexcept {
            y.store<Store>(1);
            if constexpr (HasFence) fence_seq_cst();
            second = x.load<Load>();
        });
    return first * 2 + second;
}

// Message passing: a reader that sees the flag must see the data.  The outcome is
// the flag times two, and the data.
template <WordOrder Store, WordOrder Load>
std::uint32_t run_message_passing(model::Run run) noexcept {
    Cell data{};
    Cell flag{};
    std::uint32_t seen = 0;
    run.threads(
        [&]() noexcept {
            data.store<relaxed>(1);
            flag.store<Store>(1);
        },
        [&]() noexcept {
            std::uint32_t const has_flag = flag.load<Load>();
            seen = has_flag * 2 + data.load<relaxed>();
        });
    return seen;
}

// A relaxed store after a seq_cst store can be visible before it.  So a reader can
// see the flag and not the data, also when its load of the data is seq_cst.  The
// order of the seq_cst operations is then the load first, against the order of the
// steps.
std::uint32_t run_store_after_seq_cst(model::Run run) noexcept {
    Cell data{};
    Cell flag{};
    std::uint32_t seen = 0;
    run.threads(
        [&]() noexcept {
            data.store<seq_cst>(1);
            flag.store<relaxed>(1);
        },
        [&]() noexcept {
            std::uint32_t const has_flag = flag.load<relaxed>();
            seen = has_flag * 2 + data.load<seq_cst>();
        });
    return seen;
}

// The same with relaxed operations and fences.
template <bool HasRelease, bool HasAcquire>
std::uint32_t run_message_passing_with_fences(model::Run run) noexcept {
    Cell data{};
    Cell flag{};
    std::uint32_t seen = 0;
    run.threads(
        [&]() noexcept {
            data.store<relaxed>(1);
            if constexpr (HasRelease) word::fence_words<release>();
            flag.store<relaxed>(1);
        },
        [&]() noexcept {
            std::uint32_t const has_flag = flag.load<relaxed>();
            if constexpr (HasAcquire) word::fence_words<acquire>();
            seen = has_flag * 2 + data.load<relaxed>();
        });
    return seen;
}

// Load buffering: each thread loads a cell and then stores the other one.
std::uint32_t run_load_buffering(model::Run run) noexcept {
    Cell x{};
    Cell y{};
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    run.threads(
        [&]() noexcept {
            first = x.load<relaxed>();
            y.store<relaxed>(1);
        },
        [&]() noexcept {
            second = y.load<relaxed>();
            x.store<relaxed>(1);
        });
    return first * 2 + second;
}

// Coherence: two loads of one cell never go back.  The outcome is the first value
// times three, and the second value.
std::uint32_t run_coherence(model::Run run) noexcept {
    Cell x{};
    std::uint32_t seen = 0;
    run.threads(
        [&]() noexcept {
            x.store<relaxed>(1);
            x.store<relaxed>(2);
        },
        [&]() noexcept {
            std::uint32_t const first = x.load<relaxed>();
            seen = first * 3 + x.load<relaxed>();
        });
    return seen;
}

// Two threads store one cell, and two readers must see one order of the stores.
// The outcome is one bit for each reader that saw the store of its first cell
// after the other one: 1 then 2, and 2 then 1.
std::uint32_t run_order_of_two_stores(model::Run run) noexcept {
    Cell x{};
    bool is_up = false;
    bool is_down = false;
    run.threads([&]() noexcept { x.store<relaxed>(1); }, [&]() noexcept { x.store<relaxed>(2); },
                [&]() noexcept {
                    std::uint32_t const first = x.load<relaxed>();
                    is_up = first == 1 && x.load<relaxed>() == 2;
                },
                [&]() noexcept {
                    std::uint32_t const first = x.load<relaxed>();
                    is_down = first == 2 && x.load<relaxed>() == 1;
                });
    return (is_up ? 2U : 0U) + (is_down ? 1U : 0U);
}

// Two readers of two independent writers.  The outcome 1010 (binary, 10) is two
// readers that see the two stores in two orders.
template <WordOrder Store, WordOrder Load, bool HasFence>
std::uint32_t run_independent_reads(model::Run run) noexcept {
    Cell x{};
    Cell y{};
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    auto const read = [](Cell const& before, Cell const& after) noexcept {
        std::uint32_t const early = before.load<Load>();
        if constexpr (HasFence) fence_seq_cst();
        return early * 2 + after.load<Load>();
    };
    run.threads([&]() noexcept { x.store<Store>(1); }, [&]() noexcept { y.store<Store>(1); },
                [&]() noexcept { first = read(x, y); }, [&]() noexcept { second = read(y, x); });
    return first * 4 + second;
}

// Causality through a third thread.  The outcome 110 (binary, 6) is a reader that
// sees the second store and not the first one.
template <WordOrder Store, WordOrder Load>
std::uint32_t run_causality(model::Run run) noexcept {
    Cell x{};
    Cell y{};
    std::uint32_t middle = 0;
    std::uint32_t last = 0;
    run.threads([&]() noexcept { x.store<Store>(1); },
                [&]() noexcept {
                    middle = x.load<Load>();
                    y.store<Store>(1);
                },
                [&]() noexcept {
                    std::uint32_t const has_second = y.load<Load>();
                    last = has_second * 2 + x.load<relaxed>();
                });
    return middle * 4 + last;
}

// Two threads store two cells in two orders.  The outcome 3 is the first store of
// each thread as the last one of its cell.
template <WordOrder Store>
std::uint32_t run_two_writes(model::Run run) noexcept {
    Cell x{};
    Cell y{};
    run.threads(
        [&]() noexcept {
            x.store<Store>(1);
            y.store<Store>(2);
        },
        [&]() noexcept {
            y.store<Store>(1);
            x.store<Store>(2);
        });
    return (x.load<relaxed>() == 1 ? 2U : 0U) + (y.load<relaxed>() == 1 ? 1U : 0U);
}

// What continues a release sequence: a read-modify-write of each thread, and no
// store, also not one of the thread that released.
enum class Successor : std::uint8_t {
    exchange,
    store_of_owner,
};

// The outcome is the data that a reader of the value 2 sees, or 2 for no reader.
template <Successor Kind>
std::uint32_t run_release_sequence(model::Run run) noexcept {
    Cell data{};
    Cell flag{};
    std::uint32_t seen = 2;
    run.threads(
        [&]() noexcept {
            data.store<relaxed>(1);
            flag.store<release>(1);
            if constexpr (Kind == Successor::store_of_owner) flag.store<relaxed>(2);
        },
        [&]() noexcept {
            if constexpr (Kind == Successor::exchange) flag.add<relaxed>(1);
        },
        [&]() noexcept {
            if (flag.load<acquire>() == 2) seen = data.load<relaxed>();
        });
    return seen;
}

// Two additions of one cell each take a number of their own.  The outcome is the
// two numbers, and the sum.
std::uint32_t run_additions(model::Run run) noexcept {
    Cell x{};
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    run.threads([&]() noexcept { first = x.add<relaxed>(1); }, [&]() noexcept { second = x.add<relaxed>(1); });
    return first * 8 + second * 4 + x.load<relaxed>();
}

// One of two compare-and-swaps of one value succeeds.
std::uint32_t run_two_claims(model::Run run) noexcept {
    Cell x{};
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    auto const claim = [&x](std::uint32_t mark) noexcept -> std::uint32_t {
        std::uint32_t expected = 0;
        return word::compare_exchange_word<word::CasStrength::strong, relaxed, relaxed>(x.value, expected, mark) ? 1
                                                                                                                 : 0;
    };
    run.threads([&]() noexcept { first = claim(1); }, [&]() noexcept { second = claim(2); });
    return first * 2 + second;
}

// Plain data behind a flag.  A release of the flag and an acquire of it put the
// two accesses in order.
template <WordOrder Store, WordOrder Load>
void run_plain_data(model::Run run) noexcept {
    std::uint32_t data = 0;
    Cell flag{};
    run.threads(
        [&]() noexcept {
            data = 1;
            flag.store<Store>(1);
        },
        [&]() noexcept {
            if (flag.load<Load>() == 1) run.require(data == 1, "the reader sees the flag and no data");
        });
}

// A load and a store of plain data with no atomic operation, in the two orders of
// the threads.
template <bool IsStoreFirst>
void run_plain_race(model::Run run) noexcept {
    std::uint32_t data = 0;
    std::uint32_t seen = 0;
    auto load = [&]() noexcept { seen = data; };
    auto store = [&]() noexcept { data = 1; };
    if constexpr (IsStoreFirst)
        run.threads(store, load);
    else
        run.threads(load, store);
    run.require(seen <= 1, "the load gives one of the two values");
}

// A spin that waits for the flag with Pauses pauses in each turn, as a back-off does,
// and a flag that a thread stores or does not.
template <bool HasStore, int Pauses>
void run_spin(model::Run run) noexcept {
    Cell data{};
    Cell flag{};
    run.threads(
        [&]() noexcept {
            data.store<relaxed>(1);
            if constexpr (HasStore) flag.store<release>(1);
        },
        [&]() noexcept {
            while (flag.load<acquire>() == 0)
                for (int pause = 0; pause < Pauses; ++pause)
                    CRUCIBLE_SPIN_PAUSE;
            run.require(data.load<relaxed>() == 1, "the spin ended and the data is old");
        });
}

// A spin whose turn counts itself, reads the flag, and then reads a cell with no store.
// The turn stored a value, so it stays in the execution.  The thread goes on at the news
// of the flag, also while the other thread runs.  So the other thread can see two turns.
void run_spin_with_a_store(model::Run run) noexcept {
    Cell turns{};
    Cell flag{};
    Cell spare{};
    run.threads(
        [&]() noexcept {
            for (;;) {
                static_cast<void>(turns.add<relaxed>(1));
                bool const is_open = flag.load<relaxed>() != 0;
                static_cast<void>(spare.load<relaxed>());
                if (is_open) return;
                CRUCIBLE_SPIN_PAUSE;
            }
        },
        [&]() noexcept {
            flag.store<relaxed>(1);
            run.require(turns.load<relaxed>() != 2, "the other thread saw two turns of the spin");
        });
}

// The first thread stores two cells.  A turn of the second thread can read the old value of
// the first cell and then the new value of the second one, which also tells it the new value of
// the first cell.  Its next look finds that value, so the thread goes on, and then the third
// thread does too.  With Stores, the turn that finds the second value also stores, one time, so
// the turn is a step of the program.
template <bool Stores>
void run_spin_that_learns_in_its_turn(model::Run run) noexcept {
    Cell first{};
    Cell second{};
    Cell taken{};
    Cell end{};
    run.threads(
        [&]() noexcept {
            first.store<relaxed>(1);
            second.store<release>(1);
        },
        [&]() noexcept {
            bool has_taken = !Stores;
            while (first.load<relaxed>() == 0) {
                if (second.load<acquire>() != 0 && !has_taken) {
                    taken.store<relaxed>(1);
                    has_taken = true;
                }
                CRUCIBLE_SPIN_PAUSE;
            }
            end.store<relaxed>(1);
        },
        [&]() noexcept {
            while (end.load<relaxed>() == 0)
                CRUCIBLE_SPIN_PAUSE;
        });
}

// An addition of one to the largest word gives zero, and a subtraction of one from zero
// gives the largest word.  A compare-and-swap that expects the wrapped value finds it.
template <class Word>
std::uint32_t run_wrap(model::Run run) noexcept {
    constexpr word::CasStrength kStrong = word::CasStrength::strong;
    Word cell = ::fixy::max_of<Word>;
    std::uint32_t found = 0;
    run.threads([&]() noexcept {
        static_cast<void>(word::fetch_add_word<relaxed>(cell, Word{1}));
        Word expected = 0;
        if (word::compare_exchange_word<kStrong, relaxed, relaxed>(cell, expected, Word{0})) found += 1;
        static_cast<void>(word::fetch_sub_word<relaxed>(cell, Word{1}));
        expected = ::fixy::max_of<Word>;
        if (word::compare_exchange_word<kStrong, relaxed, relaxed>(cell, expected, Word{0})) found += 2;
    });
    return found;
}

// A spin with a count of its turns.  The thread gives up after three turns, and then the
// other thread can still see the store that comes next.
void run_counted_spin(model::Run run) noexcept {
    Cell flag{};
    Cell gave_up{};
    std::uint32_t seen = 0;
    run.threads(
        [&]() noexcept {
            seen = gave_up.load<relaxed>();
            flag.store<relaxed>(1);
        },
        [&]() noexcept {
            for (int turn = 0; turn < 3; ++turn) {
                if (flag.load<relaxed>() == 1) return;
                CRUCIBLE_SPIN_PAUSE;
            }
            gave_up.store<relaxed>(1);
        });
    run.require(seen == 0, "the first thread saw that the second one gave up");
}

// A spin of a second group gives up after one turn and then reads a cell.  A thread of the first
// group with the same index read that cell in the same line, before its store.  The thread of
// the second group knows the store from its start, so its read gives no new message.
void run_counted_spin_of_second_group(model::Run run) noexcept {
    Cell flag{};
    Cell stored_between{};
    bool is_second_group = false;
    auto body = [&]() noexcept {
        if (is_second_group) {
            if (flag.load<relaxed>() == 1) return;
            CRUCIBLE_SPIN_PAUSE;
        }
        static_cast<void>(stored_between.load<relaxed>());
    };
    run.threads([]() noexcept {}, body);
    stored_between.store<relaxed>(1);
    is_second_group = true;
    run.threads([&]() noexcept { flag.store<relaxed>(1); }, body);
}

// The second thread sees 1 and then 3 only when the two threads take turns: one step of
// the first thread, one of the second, one of the first, one of the second.  Each of the
// three changes is a preemption, because the thread before it can go on.
void run_three_preemptions(model::Run run) noexcept {
    Cell count{};
    run.threads(
        [&]() noexcept {
            for (int step = 0; step < 3; ++step)
                static_cast<void>(count.add<relaxed>(1));
        },
        [&]() noexcept {
            std::uint32_t const first = count.add<relaxed>(1);
            std::uint32_t const second = count.add<relaxed>(1);
            run.require(first != 1 || second != 3, "the threads took turns");
        });
}

// The second thread sees 2 only when it preempts the first one behind its second step.
void run_late_preemption(model::Run run) noexcept {
    Cell count{};
    run.threads(
        [&]() noexcept {
            for (int step = 0; step < 3; ++step)
                static_cast<void>(count.add<relaxed>(1));
        },
        [&]() noexcept { run.require(count.add<relaxed>(1) != 2, "a thread ran behind the second step"); });
}

// A second group of threads starts after the end of the first one, so its plain
// accesses are in order with the first group.
void run_two_groups(model::Run run) noexcept {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    run.threads([&]() noexcept { first = 1; }, [&]() noexcept { second = 2; });
    run.threads([&]() noexcept { second += first; }, []() noexcept {});
    run.require(second == 3, "the second group sees each store of the first one");
}

// The two threads of the second group race.
void run_race_of_second_group(model::Run run) noexcept {
    std::uint32_t data = 0;
    run.threads([&]() noexcept { data = 1; });
    run.threads([&]() noexcept { data = 2; }, [&]() noexcept { data = 3; });
}

void check_known_outcomes() noexcept {
    expect_outcomes("store buffering, release and acquire", each_below(4),
                    run_store_buffering<release, acquire, false>);
    expect_outcomes("store buffering, seq_cst fences", each_below(4, 0), run_store_buffering<relaxed, relaxed, true>);
    expect_outcomes("store buffering, seq_cst", each_below(4, 0), run_store_buffering<seq_cst, seq_cst, false>);
    expect_outcomes("store buffering, an acquire load", each_below(4), run_store_buffering<seq_cst, acquire, false>);
    expect_outcomes("message passing, release and acquire", each_below(4, 2), run_message_passing<release, acquire>);
    expect_outcomes("message passing, a relaxed store", each_below(4), run_message_passing<relaxed, acquire>);
    expect_outcomes("message passing, a relaxed load", each_below(4), run_message_passing<release, relaxed>);
    expect_outcomes("message passing, a relaxed store after a seq_cst store", each_below(4), run_store_after_seq_cst);
    expect_outcomes("message passing, two fences", each_below(4, 2), run_message_passing_with_fences<true, true>);
    expect_outcomes("message passing, a release fence", each_below(4), run_message_passing_with_fences<true, false>);
    expect_outcomes("message passing, an acquire fence", each_below(4), run_message_passing_with_fences<false, true>);
    // C++20 has the outcome 3 too.
    expect_outcomes("load buffering, not explored", each_below(4, 3), run_load_buffering);
    expect_outcomes("coherence of two loads", only(0, 1, 2, 4, 5, 8), run_coherence);
    expect_outcomes("one order of two stores", each_below(4, 3), run_order_of_two_stores);
    expect_outcomes("independent reads, release and acquire", each_below(16),
                    run_independent_reads<release, acquire, false>);
    expect_outcomes("independent reads, seq_cst", each_below(16, 10), run_independent_reads<seq_cst, seq_cst, false>);
    expect_outcomes("independent reads, seq_cst fences", each_below(16, 10),
                    run_independent_reads<relaxed, relaxed, true>);
    expect_outcomes("causality, release and acquire", each_below(8, 6), run_causality<release, acquire>);
    expect_outcomes("causality, relaxed", each_below(8), run_causality<relaxed, relaxed>);
    expect_outcomes("two writes, release", each_below(4), run_two_writes<release>);
    expect_outcomes("two writes, seq_cst", each_below(4, 3), run_two_writes<seq_cst>);
    expect_outcomes("release sequence, an addition", only(1, 2), run_release_sequence<Successor::exchange>);
    expect_outcomes("release sequence, a store", only(0, 1, 2), run_release_sequence<Successor::store_of_owner>);
    expect_outcomes("two additions", only(1 * 4 + 2, 1 * 8 + 2), run_additions);
    expect_outcomes("two claims", only(1, 2), run_two_claims);
    expect_outcomes("a wrap of 8 bits", only(3), run_wrap<std::uint8_t>);
    expect_outcomes("a wrap of 16 bits", only(3), run_wrap<std::uint16_t>);
    expect_outcomes("a wrap of 32 bits", only(3), run_wrap<std::uint32_t>);
    expect_outcomes("a wrap of 64 bits", only(3), run_wrap<std::uint64_t>);
}

void check_failures() noexcept {
    model::explore("plain data, release and acquire", model::Limits{}, run_plain_data<release, acquire>);
    expect_failure("plain data, a relaxed store", "a data race", run_plain_data<relaxed, acquire>);
    expect_failure("plain data, a relaxed load", "a data race", run_plain_data<release, relaxed>);
    expect_failure("a plain store and a plain load", "a data race", run_plain_race<true>);
    expect_failure("a plain load and a plain store", "a data race", run_plain_race<false>);
    model::explore("two groups of threads", model::Limits{}, run_two_groups);
    expect_failure("the race of a second group", "a data race", run_race_of_second_group);
    model::explore("a spin", model::Limits{}, run_spin<true, 1>);
    model::explore("a back-off", model::Limits{}, run_spin<true, 3>);
    expect_failure("a spin with no store", "a spin waits for a store that no thread does", run_spin<false, 1>);
    expect_failure("a back-off with no store", "a spin waits for a store that no thread does", run_spin<false, 3>);
    expect_failure("a spin with a store", "the other thread saw two turns of the spin", run_spin_with_a_store);
    model::explore("a spin that learns in its turn", model::Limits{}, run_spin_that_learns_in_its_turn<false>);
    model::explore("a spin that learns and stores", model::Limits{}, run_spin_that_learns_in_its_turn<true>);
    model::explore("at most two preemptions", {.preemptions = 2}, run_three_preemptions);
    expect_failure("three preemptions", "the threads took turns", run_three_preemptions, {.preemptions = 3});
    expect_failure("no bound of the preemptions", "the threads took turns", run_three_preemptions);
    // With no count, the thread that gives up runs last, so the search says that it has
    // no such execution.  With the count, it has the one where the other thread sees it.
    expect_failure("a counted spin with no count", "a spin ends after 3 pauses with no new message", run_counted_spin);
    expect_failure("a counted spin of a second group", "a spin ends after 1 pauses with no new message",
                   run_counted_spin_of_second_group);
    expect_failure("a counted spin", "the first thread saw that the second one gave up", run_counted_spin,
                   {.idle_pauses = 3});
}

// The parts of a search take each execution with a preemption one time, and each part takes the
// executions with no preemption (SearchPart of Runtime.h).  The first preemption of the first
// failure is at the place 0, behind the first step of the first thread, so only the part 0 finds
// it.  The one of the second failure is at the place 1, so only the part 1 finds it.  Its choices
// name the turn at the place 0, which the part 1 does not vary, because a run with no part gives
// the failure again.
void check_parts() noexcept {
    auto const count_of = [](model::Limits limits) noexcept {
        return model::explore("the size of a search", limits, run_three_preemptions).executions;
    };
    std::uint64_t const whole = count_of({.preemptions = 2});
    std::uint64_t const with_none = count_of({.preemptions = 0});
    for (std::uint16_t count = 1; count <= 4; ++count) {
        std::uint64_t parts = 0;
        for (std::uint16_t index = 0; index < count; ++index)
            parts += count_of({.preemptions = 2, .part = {.index = index, .count = count}});
        std::uint64_t const expected = whole + (count - 1U) * with_none;
        if (parts != expected)
            ::fixy::fatal("{} parts of a search have {} executions in place of {}", count, parts, expected);
    }
    expect_failure("the part with three preemptions", "the threads took turns", run_three_preemptions,
                   {.preemptions = 3, .part = {.index = 0, .count = 2}});
    model::explore("the part with no failure", {.preemptions = 3, .part = {.index = 1, .count = 2}},
                   run_three_preemptions);
    expect_failure("the part with a late preemption", "a thread ran behind the second step", run_late_preemption,
                   {.preemptions = 1, .part = {.index = 1, .count = 2}});
    model::explore("the part with no late preemption", {.preemptions = 1, .part = {.index = 0, .count = 2}},
                   run_late_preemption);
}

}  // namespace

int main() {
    check_known_outcomes();
    check_failures();
    check_parts();
    return 0;
}
