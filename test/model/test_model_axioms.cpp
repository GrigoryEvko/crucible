// The model checker finds the outcomes of a program that the axioms of C++20 give.
//
// Each program has two or three threads and at most eight operations on a few cells:
// loads, stores, exchanges, compare-and-swaps and fences of each order.  The test
// computes its outcomes in three ways: the search with the reduction, the search
// that takes each order of the steps, and the axioms (test/model/Axioms.h).  The
// three sets must be equal.  A large random program runs without the second search,
// because it has too many executions there.
//
// The part barriers puts one or two barriers of the process into each small random program.  The
// axioms have no such barrier, so there the two searches must give one set.
//
// Some programs stand here in full, because few random programs have their shape.
// The other ones are random.  Their numbers come from a Philox stream whose seed is
// the number of the program, so each run has the same programs.
//
// The command
//
//   test_model_axioms large
//
// takes ten times the random programs.  Its result of 2026-12-22, in 46 s of one core:
// no difference in 15000 programs with 107644 outcomes.

#include "Axioms.h"
#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/AsymmetricFence.h>
#include <foundation/core/AtomicWord.h>
#include <foundation/core/RandomStream.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace axioms = crucible::test::model::axioms;
namespace word = ::foundation::core::detail;
namespace core = ::foundation::core;
namespace cc = ::fixy::concurrent;
using axioms::Kind;
using axioms::Operation;
using axioms::Order;
using axioms::OutcomeSet;
using axioms::Program;
using word::WordOrder;

inline constexpr std::uint64_t kPrograms = 1500;
inline constexpr std::uint64_t kLargePrograms = 15000;
// The cells of a random program.  With a third one, few programs have two threads
// that meet at one cell two times.
inline constexpr std::uint32_t kRandomCells = 2;
// The most operations of a random program that also runs with no reduction.
inline constexpr std::size_t kSmall = 5;

// The numbers of one program.
class Draws final {
public:
    explicit Draws(std::uint64_t program) noexcept : program_{program} {}

    // The next number below count.
    [[nodiscard]] std::uint8_t below(std::uint32_t count) noexcept {
        auto const stream = core::mint_random_stream(core::RandomSeed{program_}, core::RandomRegion{std::uint64_t{0}},
                                                     core::RandomOp{std::uint32_t{0}});
        std::uint32_t const drawn = stream.word(core::RandomElement{taken_});
        ++taken_;
        return ::fixy::saturating_narrow<std::uint8_t>(drawn % count);
    }

private:
    std::uint64_t program_ = 0;
    std::uint64_t taken_ = 0;
};

[[nodiscard]] Kind draw_kind(Draws& draws) noexcept {
    constexpr ::fixy::FixedArray<Kind, 10> kKinds{Kind::load,  Kind::load,     Kind::load,
                                                  Kind::load,  Kind::store,    Kind::store,
                                                  Kind::store, Kind::exchange, Kind::compare_exchange,
                                                  Kind::fence};
    return kKinds.at(::fixy::Index<10>::check(draws.below(10)).expect("a number below ten"));
}

// An order that the kind of the operation has.
[[nodiscard]] Order draw_order(Kind kind, Draws& draws) noexcept {
    constexpr ::fixy::FixedArray<Order, 3> kLoads{Order::relaxed, Order::acquire, Order::seq_cst};
    constexpr ::fixy::FixedArray<Order, 3> kStores{Order::relaxed, Order::release, Order::seq_cst};
    constexpr ::fixy::FixedArray<Order, 5> kChanges{Order::relaxed, Order::acquire, Order::release, Order::acq_rel,
                                                    Order::seq_cst};
    constexpr ::fixy::FixedArray<Order, 5> kFences{Order::acquire, Order::release, Order::acq_rel, Order::seq_cst,
                                                   Order::seq_cst};
    auto const place_of_three = [&draws]() noexcept {
        return ::fixy::Index<3>::check(draws.below(3)).expect("a number below three");
    };
    auto const place_of_five = [&draws]() noexcept {
        return ::fixy::Index<5>::check(draws.below(5)).expect("a number below five");
    };
    switch (kind) {
        case Kind::load:
            return kLoads.at(place_of_three());
        case Kind::store:
            return kStores.at(place_of_three());
        case Kind::fence:
            return kFences.at(place_of_five());
        case Kind::exchange:
        case Kind::compare_exchange:
        default:
            return kChanges.at(place_of_five());
    }
}

// Each number of a program is below 16.
[[nodiscard]] std::uint8_t small(std::uint32_t number) noexcept {
    return ::fixy::narrow<std::uint8_t>(number).expect("a number of a program is small");
}

void add_operation(Program& program, Operation const& operation) noexcept {
    static_cast<void>(program.append(operation).expect("a program has at most kOperations operations"));
}

[[nodiscard]] Program draw_program(std::uint64_t number) noexcept {
    Draws draws{number};
    std::uint32_t const threads = 2U + draws.below(2);
    constexpr std::uint32_t kMost = axioms::kOperations;
    std::uint32_t const operations = threads + draws.below(kMost - threads + 1U);
    Program program{};
    for (std::uint32_t thread = 0; thread < threads; ++thread) {
        std::uint32_t const first = operations * thread / threads;
        std::uint32_t const end = operations * (thread + 1) / threads;
        for (std::uint32_t place = first; place < end; ++place) {
            Kind const kind = draw_kind(draws);
            add_operation(program, Operation{.kind = kind,
                                             .order = draw_order(kind, draws),
                                             .thread = small(thread),
                                             .cell = draws.below(kRandomCells),
                                             .value = small(place + 1),
                                             .expected = draws.below(operations + 1U)});
        }
    }
    return program;
}

// The operation with its order as a constant, because the compiler takes the order
// of an atomic operation from a constant only.  Gives the value that it read.
template <WordOrder Success, WordOrder Failure>
[[nodiscard]] std::uint8_t run_change(Operation const& operation, std::uint32_t& cell) noexcept {
    if (operation.kind == Kind::exchange)
        return small(word::exchange_word<Success>(cell, std::uint32_t{operation.value}));
    std::uint32_t expected = operation.expected;
    static_cast<void>(word::compare_exchange_word<word::CasStrength::strong, Success, Failure>(
        cell, expected, std::uint32_t{operation.value}));
    return small(expected);
}

[[nodiscard]] std::uint8_t run_load(Order order, std::uint32_t const& cell) noexcept {
    switch (order) {
        case Order::relaxed:
            return small(word::load_word<WordOrder::relaxed>(cell));
        case Order::acquire:
            return small(word::load_word<WordOrder::acquire>(cell));
        case Order::release:
        case Order::acq_rel:
        case Order::seq_cst:
        default:
            return small(word::load_word<WordOrder::seq_cst>(cell));
    }
}
void run_store(Operation const& operation, std::uint32_t& cell) noexcept {
    std::uint32_t const value = operation.value;
    switch (operation.order) {
        case Order::relaxed:
            return word::store_word<WordOrder::relaxed>(cell, value);
        case Order::release:
            return word::store_word<WordOrder::release>(cell, value);
        case Order::acquire:
        case Order::acq_rel:
        case Order::seq_cst:
        default:
            return word::store_word<WordOrder::seq_cst>(cell, value);
    }
}
void run_fence(Order order) noexcept {
    switch (order) {
        case Order::acquire:
            return word::fence_words<WordOrder::acquire>();
        case Order::release:
            return word::fence_words<WordOrder::release>();
        case Order::acq_rel:
            return word::fence_words<WordOrder::acq_rel>();
        case Order::relaxed:
        case Order::seq_cst:
        default:
            return word::fence_words<WordOrder::seq_cst>();
    }
}

[[nodiscard]] std::uint8_t run_operation(Operation const& operation, std::uint32_t& cell) noexcept {
    switch (operation.kind) {
        case Kind::load:
            return run_load(operation.order, cell);
        case Kind::store:
            run_store(operation, cell);
            return 0;
        case Kind::fence:
            run_fence(operation.order);
            return 0;
        case Kind::exchange:
        case Kind::compare_exchange:
        default:
            break;
    }
    switch (operation.order) {
        case Order::relaxed:
            return run_change<WordOrder::relaxed, WordOrder::relaxed>(operation, cell);
        case Order::acquire:
            return run_change<WordOrder::acquire, WordOrder::acquire>(operation, cell);
        case Order::release:
            return run_change<WordOrder::release, WordOrder::relaxed>(operation, cell);
        case Order::acq_rel:
            return run_change<WordOrder::acq_rel, WordOrder::acquire>(operation, cell);
        case Order::seq_cst:
        default:
            return run_change<WordOrder::seq_cst, WordOrder::seq_cst>(operation, cell);
    }
}

// The barriers of the process that the threads of a program run: one before the operation at
// each of the two places, in the thread of that operation.  With no fence there is no barrier.
struct Barriers final {
    ::fixy::Option<cc::AsymmetricFence> fence{};
    std::size_t first = 0;
    std::size_t second = 0;

    void run_before(std::size_t place) const noexcept {
        for (cc::AsymmetricFence const& own : fence) {
            if (place == first) own.heavy();
            if (place == second) own.heavy();
        }
    }
};

// One execution of the program.
[[nodiscard]] axioms::Outcome run_program(model::Run run, Program const& program, Barriers const& barriers) noexcept {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    std::uint32_t third = 0;
    auto const cell_of = [&](Operation const& operation) noexcept -> std::uint32_t& {
        if (operation.cell == 0) return first;
        return operation.cell == 1 ? second : third;
    };
    // The digits that each thread read.
    std::uint64_t digits_of_first = 0;
    std::uint64_t digits_of_second = 0;
    std::uint64_t digits_of_third = 0;
    auto const run_thread = [&](std::uint8_t thread, std::uint64_t& digits) noexcept {
        std::size_t place = 0;
        for (Operation const& operation : program) {
            if (operation.thread == thread) {
                barriers.run_before(place);
                digits |= axioms::digit_of(place, run_operation(operation, cell_of(operation)));
            }
            ++place;
        }
    };
    run.threads([&]() noexcept { run_thread(0, digits_of_first); }, [&]() noexcept { run_thread(1, digits_of_second); },
                [&]() noexcept { run_thread(2, digits_of_third); });
    std::uint64_t const last = axioms::digit_of(axioms::kOperations, small(first))
                             | axioms::digit_of(axioms::kOperations + 1, small(second))
                             | axioms::digit_of(axioms::kOperations + 2, small(third));
    return axioms::Outcome{digits_of_first | digits_of_second | digits_of_third | last};
}

struct Totals final {
    std::uint64_t outcomes = 0;
    std::uint64_t executions = 0;
    std::uint64_t repeats = 0;
    std::uint64_t executions_with_each_order = 0;
};

[[nodiscard]] OutcomeSet search_outcomes(Program const& program, Barriers const& barriers, bool is_reduced,
                                         std::uint64_t& executions, std::uint64_t& repeats) noexcept {
    OutcomeSet found{};
    model::Explored const explored =
        model::explore("a random program", model::Limits{.is_reduced = is_reduced},
                       [&](model::Run run) noexcept { found.insert(run_program(run, program, barriers)); });
    executions += explored.executions;
    repeats += explored.repeats;
    return found;
}

void print_program(Program const& program) noexcept {
    for (Operation const& operation : program) {
        ::fixy::report(::fixy::Sink::Err, "  thread {} kind {} order {} cell {} value {} expected {}\n",
                       operation.thread, static_cast<std::uint8_t>(operation.kind),
                       static_cast<std::uint8_t>(operation.order), operation.cell, operation.value, operation.expected);
    }
}

void expect_equal(std::uint64_t number, Program const& program, OutcomeSet const& found, OutcomeSet const& expected,
                  ::fixy::TextView name) noexcept {
    bool const has_each = found.holds_each_of(expected);
    bool const has_more = !expected.holds_each_of(found);
    if (has_each && !has_more) return;
    ::fixy::report(::fixy::Sink::Err, "program {}, {}: {} outcomes, and {} expected ones\n", number, name, found.size(),
                   expected.size());
    ::fixy::report(::fixy::Sink::Err, "  the search missed one: {}, it has one too many: {}\n", !has_each, has_more);
    print_program(program);
    ::fixy::fatal("the search gives other outcomes than the expected ones");
}

// The three ways give one set of outcomes.
void check_program(std::uint64_t number, Program const& program, bool has_each_order, Totals& totals) noexcept {
    OutcomeSet const expected = axioms::find_outcomes(program);
    totals.outcomes += expected.size();
    expect_equal(number, program, search_outcomes(program, Barriers{}, true, totals.executions, totals.repeats),
                 expected, "with the reduction");
    if (!has_each_order) return;
    std::uint64_t none = 0;
    expect_equal(number, program, search_outcomes(program, Barriers{}, false, totals.executions_with_each_order, none),
                 expected, "with each order");
}

// The two searches give one set of outcomes for a program with barriers of the process.  The
// axioms have no such barrier, so the search that takes each order gives the expected set.
void check_barriers(std::uint64_t number, Program const& program, cc::AsymmetricFence fence, Totals& totals) noexcept {
    std::size_t const operations = program.size();
    Barriers const barriers{
        .fence = ::fixy::some(fence), .first = number % operations, .second = (number / operations) % operations};
    std::uint64_t none = 0;
    OutcomeSet const expected = search_outcomes(program, barriers, false, totals.executions_with_each_order, none);
    totals.outcomes += expected.size();
    expect_equal(number, program, search_outcomes(program, barriers, true, totals.executions, totals.repeats), expected,
                 "with barriers and the reduction");
}

template <class... Operations>
[[nodiscard]] Program program_of(Operations const&... operations) noexcept {
    Program program{};
    (add_operation(program, operations), ...);
    return program;
}

// A release store and a seq_cst load that reads it put two seq_cst operations of two
// threads in order.  Only then does the last load have to see the first store.
[[nodiscard]] Program order_through_a_release() noexcept {
    return program_of(Operation{.kind = Kind::store, .order = Order::seq_cst, .thread = 0, .cell = 0, .value = 1},
                      Operation{.kind = Kind::store, .order = Order::release, .thread = 0, .cell = 1, .value = 2},
                      Operation{.kind = Kind::load, .order = Order::seq_cst, .thread = 1, .cell = 1},
                      Operation{.kind = Kind::store, .order = Order::seq_cst, .thread = 2, .cell = 1, .value = 4},
                      Operation{.kind = Kind::load, .order = Order::seq_cst, .thread = 2, .cell = 0});
}

// The first load after a fence can put the fence before a seq_cst store that the
// second load says nothing about.
[[nodiscard]] Program two_loads_after_a_fence() noexcept {
    return program_of(Operation{.kind = Kind::store, .order = Order::relaxed, .thread = 0, .cell = 1, .value = 1},
                      Operation{.kind = Kind::fence, .order = Order::seq_cst, .thread = 0},
                      Operation{.kind = Kind::load, .order = Order::relaxed, .thread = 0, .cell = 0},
                      Operation{.kind = Kind::load, .order = Order::relaxed, .thread = 0, .cell = 0},
                      Operation{.kind = Kind::store, .order = Order::seq_cst, .thread = 1, .cell = 0, .value = 5},
                      Operation{.kind = Kind::load, .order = Order::seq_cst, .thread = 1, .cell = 1},
                      Operation{.kind = Kind::store, .order = Order::relaxed, .thread = 2, .cell = 0, .value = 7});
}

// A load before a fence puts the seq_cst store that it reads before the fence.
[[nodiscard]] Program load_before_a_fence() noexcept {
    return program_of(Operation{.kind = Kind::load, .order = Order::relaxed, .thread = 0, .cell = 0},
                      Operation{.kind = Kind::fence, .order = Order::seq_cst, .thread = 0},
                      Operation{.kind = Kind::load, .order = Order::relaxed, .thread = 0, .cell = 1},
                      Operation{.kind = Kind::store, .order = Order::seq_cst, .thread = 1, .cell = 0, .value = 4},
                      Operation{.kind = Kind::store, .order = Order::seq_cst, .thread = 2, .cell = 1, .value = 5},
                      Operation{.kind = Kind::load, .order = Order::seq_cst, .thread = 2, .cell = 0});
}

// The first fence happens before a relaxed store of a different thread, and a relaxed
// load before the second fence reads that store.  This gives no happens-before between
// the fences.  So only the read puts them in order, and the last load must then see
// the first store.
[[nodiscard]] Program two_fences_and_a_relaxed_store() noexcept {
    return program_of(Operation{.kind = Kind::store, .order = Order::relaxed, .thread = 0, .cell = 1, .value = 1},
                      Operation{.kind = Kind::fence, .order = Order::seq_cst, .thread = 0},
                      Operation{.kind = Kind::store, .order = Order::release, .thread = 0, .cell = 2, .value = 3},
                      Operation{.kind = Kind::load, .order = Order::acquire, .thread = 1, .cell = 2},
                      Operation{.kind = Kind::store, .order = Order::relaxed, .thread = 1, .cell = 0, .value = 5},
                      Operation{.kind = Kind::load, .order = Order::relaxed, .thread = 2, .cell = 0},
                      Operation{.kind = Kind::fence, .order = Order::seq_cst, .thread = 2},
                      Operation{.kind = Kind::load, .order = Order::relaxed, .thread = 2, .cell = 1});
}

}  // namespace

int main() {
    bool const is_large = model::is_large_run();
    std::uint64_t const programs = is_large ? kLargePrograms : kPrograms;
    // The drawn programs take too long for one test of the gate, so the part odd_numbers takes each second one.
    bool const is_odd_part = model::is_part_run("odd_numbers");
    bool const has_barriers = model::is_part_run("barriers");
    Totals totals{};
    if (!is_odd_part && !has_barriers) {
        check_program(programs, order_through_a_release(), true, totals);
        check_program(programs + 1, two_loads_after_a_fence(), true, totals);
        check_program(programs + 2, load_before_a_fence(), true, totals);
        check_program(programs + 3, two_fences_and_a_relaxed_store(), true, totals);
    }
    std::uint64_t const step = is_large || has_barriers ? 1 : 2;
    std::uint64_t drawn = 0;
    // The program registers for the barrier before its first execution (test/model/Doors.cpp).
    ::fixy::BgLoadCtx const context{::foundation::effects::testing::bg()};
    cc::AsymmetricFence const fence = cc::mint_asymmetric_fence(context);
    if (has_barriers && fence.kind() != cc::FenceKind::expedited)
        ::fixy::fatal("the kernel of the host has no expedited barrier");
    for (std::uint64_t number = is_odd_part ? 1 : 0; number < programs; number += step) {
        Program const program = draw_program(number);
        bool const is_small = program.size() <= kSmall;
        if (has_barriers && !is_small) continue;
        if (has_barriers)
            check_barriers(number, program, fence, totals);
        else
            check_program(number, program, is_small, totals);
        ++drawn;
    }
    ::fixy::report(::fixy::Sink::Out, "  {} programs, {} outcomes, {} executions and {} repeats, {} with each order\n",
                   drawn, totals.outcomes, totals.executions, totals.repeats, totals.executions_with_each_order);
    return 0;
}
