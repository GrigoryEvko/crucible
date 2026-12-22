// The cost of the FP control door (foundation/os/FpControl.h).
//
// A pool worker sets the FP control register of its thread to the mode of
// each task, so the cost of one write of the register is a cost of each task
// with a mode that differs from the mode of the task before it.  A write of
// MXCSR can serialize the FP pipeline, and the bench measures that too.
//
// The one write of the base is a private member of FpScope, so each write
// of a row is a write of a scope.
//
// The rows:
//   read             one read of the register
//   scope, same      the open and the end of a scope of the mode of the
//                    register, which writes nothing
//   scope, other     the open and the end of a scope of another mode, which
//                    writes the register two times
//   mul              one multiply of a value in memory, with no scope
//   scope + mul      the multiply in a scope of the mode of the register.  GCC
//                    does not see into the scope or its body, so the row holds
//                    the two calls, and the gap to the row mul is the cost of
//                    a scope around a small body
//   mul chain        eight dependent multiplies, with no write
//   scope + chain    the chain in a scope of another mode, so each call
//                    changes the register two times
//
// The host of the tree is x86_64, so this bench measures MXCSR.  An aarch64
// host measures FPCR with the same rows.  Each line gives the percentiles of
// one call in picoseconds, the cycles of one call, and the coefficient of
// variation in thousandths.

#include <fixy/Core.h>
#include <foundation/core/FpMode.h>
#include <foundation/os/FpControl.h>

#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

// A time in nanoseconds, as the nearest integer of picoseconds.
[[nodiscard]] std::uint64_t picoseconds(double nanoseconds) noexcept {
    return static_cast<std::uint64_t>(nanoseconds * 1000.0 + 0.5);
}

// The reports of the seven rows, for the JSON tail.
using RowReports = fixy::FixedList<bench::Report, 7>;

// Writes one line, the name of the row and the percentiles of its samples, and
// keeps the report for the JSON tail.
void keep_row(RowReports& reports, fixy::TextView name, bench::Report measured) noexcept {
    bench::print("{}  p50={} ps  p99={} ps  max={} ps  cycles={}  cv={} permille\n", name,
                 picoseconds(measured.pct.p50), picoseconds(measured.pct.p99), picoseconds(measured.pct.max),
                 static_cast<std::uint64_t>(measured.cycles_per_op + 0.5),
                 static_cast<std::uint64_t>(measured.pct.cv * 1000.0 + 0.5));
    bench::add_report(reports, std::move(measured));
}

// Eight dependent multiplies.  The factor is one, so the value stays the
// same, and the compiler keeps each multiply because the value goes to
// do_not_optimize.
[[nodiscard, gnu::noipa]] double multiply_chain(double value, double factor) noexcept {
    for (int step = 0; step < 8; ++step) {
        value *= factor;
    }
    return value;
}

bench::Report read_register() {
    return bench::run("read", [] {
        os::FpControlWord const word = os::FpControlWord::read();
        bench::do_not_optimize(word);
    });
}

bench::Report chain_alone() {
    double value = 1.0;
    // The value of the chain stays in memory between two calls, so its sink
    // is the sink of an object in memory.  The form that is not const of
    // do_not_optimize() would put a second load and store in the chain.
    return bench::run("mul chain", [&value] {
        value = multiply_chain(value, 1.0);
        bench::mark_changed(value);
    });
}

bench::Report multiply_alone() {
    double value = 1.0;
    double factor = 1.0;
    bench::mark_changed(factor);
    return bench::run("mul", [&value, &factor] {
        value *= factor;
        bench::mark_changed(value);
    });
}

bench::Report scope_and_multiply() {
    double value = 1.0;
    double factor = 1.0;
    bench::mark_changed(factor);
    return bench::run("scope + mul", [&value, &factor] {
        value = os::with_fp_scope<core::kFpModeIeee>(
            [&value, &factor](os::FpScope<core::kFpModeIeee> const&) noexcept { return value * factor; });
        bench::mark_changed(value);
    });
}

bench::Report scope_and_chain() {
    double value = 1.0;
    return bench::run("scope + chain", [&value] {
        os::with_fp_scope<core::kFpModeFlushToZero>([&value](os::FpScope<core::kFpModeFlushToZero> const&) noexcept {
            value = multiply_chain(value, 1.0);
            bench::mark_changed(value);
        });
    });
}

bench::Report scope_same() {
    return bench::run("scope, same", [] {
        os::with_fp_scope<core::kFpModeIeee>(
            [](os::FpScope<core::kFpModeIeee> const& scope) noexcept { bench::do_not_optimize(scope.epoch()); });
    });
}

bench::Report scope_other() {
    return bench::run("scope, other", [] {
        os::with_fp_scope<core::kFpModeFlushToZero>(
            [](os::FpScope<core::kFpModeFlushToZero> const& scope) noexcept { bench::do_not_optimize(scope.epoch()); });
    });
}

}  // namespace

int main() {
    bench::elevate_priority();
    bench::print("=== fp_control: the cost of one read of the FP control register and of one FP scope\n");
    RowReports reports{};
    keep_row(reports, "read          ", read_register());
    keep_row(reports, "scope, same   ", scope_same());
    keep_row(reports, "scope, other  ", scope_other());
    keep_row(reports, "mul           ", multiply_alone());
    keep_row(reports, "scope + mul   ", scope_and_multiply());
    keep_row(reports, "mul chain     ", chain_alone());
    keep_row(reports, "scope + chain ", scope_and_chain());
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
