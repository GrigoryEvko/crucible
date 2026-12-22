#pragma once

// The outcomes of a small concurrent program by the axioms of C++20, with no
// machine and no search over the steps.
//
//   find_outcomes(program)   each outcome of the program
//
// A program has some threads of a few operations on three cells.  An execution of it
// is a choice of the store that each load reads, and an order of the stores of each
// cell.  find_outcomes goes through each choice and keeps the ones that the axioms
// permit.  So it is an oracle for the memory of the model checker, and it shares no
// code with it.
//
// The axioms, for the relations of the standard
//   coherence   when A happens before B, B does not stand before A in the coherence
//               order of their cell
//   atomicity   a read-modify-write stands directly after the store that it reads
//   seq_cst     the seq_cst operations have one order (test/model/SeqCst.h says
//               which pairs it holds)
//   No execution has a cycle of the order in the threads and the reads.  That
//   leaves out load buffering, as the model checker does.

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model::axioms {

inline constexpr std::size_t kOperations = 8;
inline constexpr std::size_t kCells = 3;
// The operations and the first store of each cell.
inline constexpr std::size_t kEvents = kOperations + kCells;

enum class Kind : std::uint8_t {
    load,
    store,
    // An exchange, and a compare-and-swap that expects expected.
    exchange,
    compare_exchange,
    fence,
};

enum class Order : std::uint8_t {
    relaxed,
    acquire,
    release,
    acq_rel,
    seq_cst,
};

// One operation.  value is what it stores.  No two operations of a program store
// one value, and no operation stores a zero, which is the first value of a cell.
struct Operation final {
    Kind kind = Kind::load;
    Order order = Order::relaxed;
    std::uint8_t thread = 0;
    std::uint8_t cell = 0;
    std::uint8_t value = 0;
    std::uint8_t expected = 0;
};

// The operations of each thread stand in their order.
using Program = ::fixy::FixedList<Operation, kOperations>;

// An outcome has four bits for the value that each operation read, and four bits
// for the last value of each cell.
struct OutcomeTag final {};
using Outcome = ::fixy::Id<OutcomeTag, std::uint64_t>;
[[nodiscard]] constexpr std::uint64_t digit_of(std::size_t place, std::uint8_t value) noexcept {
    return std::uint64_t{value} << (4 * place);
}

// A set of outcomes in the order in which they came.
class OutcomeSet final {
public:
    // Complexity: linear in the outcomes.
    void insert(Outcome outcome) noexcept {
        if (has(outcome)) return;
        static_cast<void>(outcomes_.append(outcome).expect("a program has at most kMost outcomes"));
    }
    [[nodiscard]] bool has(Outcome outcome) const noexcept {
        for (Outcome const known : outcomes_)
            if (known == outcome) return true;
        return false;
    }
    [[nodiscard]] std::size_t size() const noexcept { return outcomes_.size(); }
    [[nodiscard]] bool holds_each_of(OutcomeSet const& other) const noexcept {
        for (Outcome const outcome : other.outcomes_)
            if (!has(outcome)) return false;
        return true;
    }

private:
    static constexpr std::size_t kMost = 2048;
    ::fixy::FixedList<Outcome, kMost> outcomes_{};
};

namespace detail {

using EventIndex = ::fixy::Index<kEvents>;

// A relation of the events: for each event, one bit for each event after it.
class Relation final {
public:
    [[nodiscard]] bool has(EventIndex first, EventIndex second) const noexcept {
        return (after_.at(first) >> second.raw() & 1U) != 0;
    }
    void add(EventIndex first, EventIndex second) noexcept {
        after_.set(first, after_.at(first) | std::uint32_t{1} << second.raw());
    }
    void close() noexcept {
        for (EventIndex const middle : after_.indices()) {
            for (EventIndex const first : after_.indices())
                if (has(first, middle)) after_.set(first, after_.at(first) | after_.at(middle));
        }
    }
    [[nodiscard]] bool has_cycle() const noexcept {
        for (EventIndex const event : after_.indices())
            if (has(event, event)) return true;
        return false;
    }

private:
    ::fixy::FixedArray<std::uint32_t, kEvents> after_{};
};

// One candidate execution: the operations, then the first store of each cell.
class Execution final {
public:
    explicit Execution(Program const& program) noexcept : program_{program} {}

    // Puts each permitted outcome into found.  Complexity: exponential in the
    // operations.
    void find(OutcomeSet& found) noexcept { choose_source_(0, found); }

private:
    [[nodiscard]] static EventIndex event_(std::size_t raw) noexcept {
        return EventIndex::check(raw).expect("an event is below kEvents");
    }
    [[nodiscard]] static EventIndex first_store_(std::size_t cell) noexcept { return event_(kOperations + cell); }
    [[nodiscard]] bool is_first_store_(EventIndex event) const noexcept { return event.raw() >= kOperations; }
    [[nodiscard]] bool exists_(EventIndex event) const noexcept {
        return is_first_store_(event) || event.raw() < program_.size();
    }
    // The operation of event, and a relaxed store for the first store of a cell.
    [[nodiscard]] Operation operation_(EventIndex event) const noexcept {
        if (is_first_store_(event))
            return Operation{.kind = Kind::store,
                             .cell = ::fixy::saturating_narrow<std::uint8_t>(event.raw() - kOperations)};
        return *program_.view().get(event.raw()).expect("the event exists");
    }

    [[nodiscard]] static bool can_store_(Kind kind) noexcept { return kind != Kind::load && kind != Kind::fence; }
    [[nodiscard]] static bool can_read_(Kind kind) noexcept { return kind != Kind::store && kind != Kind::fence; }
    [[nodiscard]] EventIndex source_of_(EventIndex event) const noexcept { return event_(source_.at(event)); }
    [[nodiscard]] std::uint8_t value_read_(EventIndex event) const noexcept {
        return operation_(source_of_(event)).value;
    }
    // A compare-and-swap that reads a different value stores nothing.
    [[nodiscard]] bool has_stored_(EventIndex event) const noexcept {
        Operation const operation = operation_(event);
        if (operation.kind == Kind::compare_exchange) return value_read_(event) == operation.expected;
        return can_store_(operation.kind);
    }
    [[nodiscard]] bool has_read_(EventIndex event) const noexcept { return can_read_(operation_(event).kind); }
    // The order of a failed compare-and-swap is the one of a load.
    [[nodiscard]] Order order_(EventIndex event) const noexcept {
        Operation const operation = operation_(event);
        if (operation.kind != Kind::compare_exchange || has_stored_(event)) return operation.order;
        if (operation.order == Order::acq_rel) return Order::acquire;
        return operation.order == Order::release ? Order::relaxed : operation.order;
    }
    [[nodiscard]] bool is_acquire_(EventIndex event) const noexcept {
        Order const order = order_(event);
        return order == Order::acquire || order == Order::acq_rel || order == Order::seq_cst;
    }
    [[nodiscard]] bool is_release_(EventIndex event) const noexcept {
        Order const order = order_(event);
        return order == Order::release || order == Order::acq_rel || order == Order::seq_cst;
    }
    [[nodiscard]] bool is_fence_(EventIndex event) const noexcept { return operation_(event).kind == Kind::fence; }
    [[nodiscard]] bool is_same_cell_(EventIndex first, EventIndex second) const noexcept {
        return !is_fence_(first) && !is_fence_(second) && operation_(first).cell == operation_(second).cell;
    }
    // The order in a thread.  The first stores come before each operation.
    [[nodiscard]] bool is_sequenced_(EventIndex first, EventIndex second) const noexcept {
        if (is_first_store_(first)) return !is_first_store_(second);
        return !is_first_store_(second) && first < second && operation_(first).thread == operation_(second).thread;
    }

    // Chooses the store that each operation reads.
    void choose_source_(std::size_t raw, OutcomeSet& found) noexcept {
        if (raw == program_.size()) return choose_order_(0, found);
        EventIndex const event = event_(raw);
        if (!has_read_(event)) return choose_source_(raw + 1, found);
        for (EventIndex const source : place_.indices()) {
            if (!exists_(source) || source == event || !can_store_(operation_(source).kind)) continue;
            if (!is_same_cell_(source, event)) continue;
            source_.set(event, source.raw());
            choose_source_(raw + 1, found);
        }
    }

    // Chooses the place of each store in the order of its cell: the store goes
    // before a number of the stores that came first.
    void choose_order_(std::size_t raw, OutcomeSet& found) noexcept {
        if (raw == 0) {
            for (std::size_t cell = 0; cell < kCells; ++cell)
                place_.set(first_store_(cell), 0);
        }
        if (raw == program_.size()) return keep_when_permitted_(found);
        EventIndex const event = event_(raw);
        if (!has_stored_(event)) return choose_order_(raw + 1, found);
        auto const before = place_;
        std::uint32_t count = 0;
        for (EventIndex const other : place_.indices())
            if (is_placed_(other, raw) && is_same_cell_(other, event)) ++count;
        for (std::uint32_t place = 1; place <= count; ++place) {
            for (EventIndex const other : place_.indices()) {
                if (is_placed_(other, raw) && is_same_cell_(other, event) && place_.at(other) >= place)
                    place_.set(other, place_.at(other) + 1);
            }
            place_.set(event, place);
            choose_order_(raw + 1, found);
            place_ = before;
        }
    }
    [[nodiscard]] bool is_placed_(EventIndex event, std::size_t raw) const noexcept {
        return is_first_store_(event) || (event.raw() < raw && has_stored_(event));
    }

    // The axioms.

    // True when first stands before second in the coherence order.
    [[nodiscard]] bool is_coherent_before_(EventIndex first, EventIndex second) const noexcept {
        if (first == second || !is_same_cell_(first, second)) return false;
        std::uint32_t const early = place_.at(has_stored_(first) ? first : source_of_(first));
        std::uint32_t const late = place_.at(has_stored_(second) ? second : source_of_(second));
        return early < late || (early == late && has_stored_(first));
    }

    // The store of the release sequence head that read takes its value from, or a
    // later part of the sequence: a chain of read-modify-writes.
    [[nodiscard]] bool reads_sequence_of_(EventIndex head, EventIndex read) const noexcept {
        EventIndex store = source_of_(read);
        for (std::size_t length = 0; length < kEvents; ++length) {
            if (store == head) return true;
            if (is_first_store_(store) || !has_read_(store)) return false;
            store = source_of_(store);
        }
        return false;
    }
    [[nodiscard]] bool synchronizes_(EventIndex first, EventIndex second) const noexcept {
        if (is_first_store_(first) || is_first_store_(second) || !is_release_(first) || !is_acquire_(second))
            return false;
        for (EventIndex const store : place_.indices()) {
            if (!exists_(store) || is_first_store_(store) || !has_stored_(store)) continue;
            if (is_fence_(first) ? !is_sequenced_(first, store) : store != first) continue;
            for (EventIndex const read : place_.indices()) {
                if (!exists_(read) || !has_read_(read)) continue;
                if (is_fence_(second) ? !is_sequenced_(read, second) : read != second) continue;
                if (reads_sequence_of_(store, read)) return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool is_seq_cst_(EventIndex event) const noexcept {
        return !is_first_store_(event) && order_(event) == Order::seq_cst;
    }

    // The outcome of the candidate, when each axiom holds.
    void keep_when_permitted_(OutcomeSet& found) noexcept {
        for (EventIndex const event : place_.indices()) {
            if (!exists_(event) || is_first_store_(event) || !has_read_(event)) continue;
            if (!has_stored_(source_of_(event))) return;
            if (has_stored_(event) && place_.at(event) != place_.at(source_of_(event)) + 1) return;
        }
        Relation happens{};
        Relation reads{};
        for (EventIndex const first : place_.indices()) {
            for (EventIndex const second : place_.indices()) {
                if (!exists_(first) || !exists_(second) || first == second) continue;
                bool const is_sequenced = is_sequenced_(first, second);
                bool const is_source = !is_first_store_(second) && has_read_(second) && source_of_(second) == first;
                if (is_sequenced || synchronizes_(first, second)) happens.add(first, second);
                if (is_sequenced || is_source) reads.add(first, second);
            }
        }
        happens.close();
        reads.close();
        if (happens.has_cycle() || reads.has_cycle()) return;
        for (EventIndex const first : place_.indices()) {
            for (EventIndex const second : place_.indices()) {
                if (exists_(first) && exists_(second) && happens.has(first, second)
                    && is_coherent_before_(second, first))
                    return;
            }
        }
        if (!has_seq_cst_order_(happens)) return;
        found.insert(outcome_());
    }

    [[nodiscard]] bool has_seq_cst_order_(Relation const& happens) const noexcept {
        Relation order{};
        for (EventIndex const first : place_.indices()) {
            for (EventIndex const second : place_.indices()) {
                if (!exists_(first) || !exists_(second) || !is_seq_cst_(first) || !is_seq_cst_(second)) continue;
                if (happens.has(first, second)) order.add(first, second);
                for (EventIndex const early : place_.indices()) {
                    if (!exists_(early) || !(early == first || (is_fence_(first) && happens.has(first, early))))
                        continue;
                    for (EventIndex const late : place_.indices()) {
                        if (!exists_(late) || !(late == second || (is_fence_(second) && happens.has(late, second))))
                            continue;
                        if (is_coherent_before_(early, late)) order.add(first, second);
                    }
                }
            }
        }
        order.close();
        return !order.has_cycle();
    }

    [[nodiscard]] Outcome outcome_() const noexcept {
        std::uint64_t digits = 0;
        for (std::size_t raw = 0; raw < program_.size(); ++raw)
            if (has_read_(event_(raw))) digits |= digit_of(raw, value_read_(event_(raw)));
        for (std::size_t cell = 0; cell < kCells; ++cell) {
            EventIndex last = first_store_(cell);
            for (EventIndex const event : place_.indices()) {
                if (exists_(event) && is_same_cell_(event, last) && has_stored_(event)
                    && place_.at(event) > place_.at(last))
                    last = event;
            }
            digits |= digit_of(kOperations + cell, operation_(last).value);
        }
        return Outcome{digits};
    }

    Program const& program_;
    // The store that each operation reads, as the number of its event, and the place
    // of each store in the order of its cell.
    ::fixy::FixedArray<std::size_t, kEvents> source_{};
    ::fixy::FixedArray<std::uint32_t, kEvents> place_{};
};

}  // namespace detail

[[nodiscard]] inline OutcomeSet find_outcomes(Program const& program) noexcept {
    OutcomeSet found{};
    detail::Execution{program}.find(found);
    return found;
}

}  // namespace crucible::test::model::axioms
