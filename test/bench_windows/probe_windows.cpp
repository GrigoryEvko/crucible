// The probe of the scan of the timed windows (check_windows.py, the probe).
//
// Two rows read one cell that no body writes.  run_kept_row gives the cell to
// the input sink of the harness first, so each call of its body reads the
// cell.  run_lost_row reads the cell with no input sink.  The optimizer then
// reads the cell one time before the timed loop, and the loop holds only its
// counter.  The check must accept the first row and refuse the second.
//
// Two more rows add one to the word of a state through its input sink.
// run_state_row reaches the state through the reference of its lambda, and
// run_with_state_row gives the state to run_with.  The check compares their
// timed loops: the loop of a row through run_with has the same instructions
// as through run.
//
// Three more rows call a print before the row on each path.  run_after_print_row
// prints through bench::print, a door of the harness that GCC cannot see into
// (the print doors of bench/bench_harness.h).  The other two print through
// print_cold_form, a function of only a call of report().  GCC takes that
// function for unlikely executed, so the code after it is cold code.
// run_after_cold_door_row is a row of the harness there, and Run::measure keeps
// its loop in hot code.  run_own_clock_row times a loop in its own function with
// the clock of the harness, so its loop is cold code.  The check must find each
// window of the first two rows in hot code and a window of the third one in cold
// code (the placement).
//
// The last row times a loop of stores between raw reads of the TSC, and its
// end read has no store drain.  The check must refuse it (the drain).  The
// test compiles the probe and reads its object, and it runs no row.

#include "bench_harness.h"

#include <cstdint>

namespace {

// The cell of the two rows.  Each row only reads it.
std::uint64_t probe_cell = 7;

// A row whose body reads the cell after its input sink.
[[gnu::used, gnu::noinline]] bench::Report run_kept_row() {
    return bench::run("kept", [] {
        bench::mark_changed(probe_cell);
        std::uint64_t const value = probe_cell;
        bench::do_not_optimize(value);
    });
}

// A row whose body reads the cell with no input sink: the control of the
// check.
[[gnu::used, gnu::noinline]] bench::Report run_lost_row() {
    return bench::run("lost", [] {
        std::uint64_t const value = probe_cell;
        bench::do_not_optimize(value);
    });
}

// The state of the two rows of a state: one word in memory.
struct ProbeState {
    std::uint64_t word = 0;
};

// One call of the body of a row of a state.
[[gnu::always_inline]] inline void add_one(ProbeState& state) noexcept {
    state.word += 1;
    bench::mark_changed(state.word);
}

// A row that reaches its state through the reference of its lambda.
[[gnu::used, gnu::noinline]] bench::Report run_state_row() {
    ProbeState state{};
    bench::Report report = bench::run("state", [&state] { add_one(state); });
    bench::do_not_optimize(state.word);
    return report;
}

// The same row through run_with, which holds the state.
[[gnu::used, gnu::noinline]] bench::Report run_with_state_row() {
    auto [report, state] =
        bench::run_with("state with", ProbeState{}, [](ProbeState& held) noexcept { add_one(held); });
    bench::do_not_optimize(state.word);
    return report;
}

// A row after a print of the harness.
[[gnu::used, gnu::noinline]] bench::Report run_after_print_row() {
    bench::print("the row after a print of the harness\n");
    return bench::run("after print", [] {
        bench::mark_changed(probe_cell);
        std::uint64_t const value = probe_cell;
        bench::do_not_optimize(value);
    });
}

// A door of the cold form: its body is only a call of the cold report(), so
// GCC takes it for unlikely executed.  It is the form of bench::print with no
// noipa.
[[gnu::noinline]] void print_cold_form(::fixy::Fmt<> const& text) noexcept { ::fixy::report(::fixy::Sink::Out, text); }

// A row of the harness after the door of the cold form.
[[gnu::used, gnu::noinline]] bench::Report run_after_cold_door_row() {
    print_cold_form("the row after a door of the cold form\n");
    return bench::run("after cold door", [] {
        bench::mark_changed(probe_cell);
        std::uint64_t const value = probe_cell;
        bench::do_not_optimize(value);
    });
}

// A loop that its own function times after the door of the cold form: the
// control of the placement.
[[gnu::used, gnu::noinline]] std::uint64_t run_own_clock_row() {
    print_cold_form("the loop after a door of the cold form\n");
    std::uint64_t const started = bench::rdtsc_start();
    for (std::uint64_t index = 0; index < 64; ++index) {
        bench::mark_changed(probe_cell);
        std::uint64_t const value = probe_cell;
        bench::do_not_optimize(value);
    }
    return bench::rdtsc_end() - started;
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[undrained-end-read]: a loop of stores between raw reads of the TSC with no store drain, the control of the check of the drain")

namespace {

// The cell that the row of the drain writes.
std::uint64_t stored_cell = 0;

// A loop of stores into the cell between two reads of the TSC, with the
// fences of the reads of the harness and no store drain: the end read has no
// MFENCE before it.  The control of the check of the drain.
[[gnu::used, gnu::noinline]] std::uint64_t run_undrained_row() {
    __builtin_ia32_lfence();
    std::uint64_t const started = __builtin_ia32_rdtsc();
    for (std::uint64_t index = 0; index < 64; ++index) {
        stored_cell = index;
        bench::clobber_memory();
    }
    unsigned int aux = 0;
    std::uint64_t const ended = __builtin_ia32_rdtscp(&aux);
    __builtin_ia32_lfence();
    return ended - started;
}

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
