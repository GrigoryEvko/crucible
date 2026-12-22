// Microbench of the doors of the dense slot of a thread
// (foundation/ThreadSlot.h) on one thread, with one access of a
// ThreadLocalRef as the reference.
//
// After the claim of the slot of the thread, current_thread_slot() is one
// load of the initial-exec thread storage, its test, and one mask of the
// index of the block.  current_thread_slot_key() adds one acquire load of the
// generation word of the slot.  The add of own_slot_cell is the add of a
// sharded counter: the load of the thread storage, and one load, one add and
// one store of the cell.  The reference is ThreadLocalRef::peek, the steady
// path of a cell of each thread.
//
// Each line gives the percentiles of one operation in picoseconds, and the
// coefficient of variation in thousandths.  The last lines give the ratio of
// the median of each operation to the median of the reference, in
// thousandths.  The Report family writes integers only.

#include <fixy/Core.h>
#include <foundation/ThreadLocalRef.h>
#include <foundation/SlotCell.h>
#include <foundation/ThreadSlot.h>

#include <cstdint>
#include <utility>

#include "bench_harness.h"

// A tag needs a stable identity, so it stands in a named namespace.
namespace bench_thread_slot {

struct ReferenceTag {};

}  // namespace bench_thread_slot

namespace {

using ReferenceCell = ::foundation::ThreadLocalRef<bench_thread_slot::ReferenceTag, std::uint64_t>;

// A time in nanoseconds, as the nearest count of picoseconds.
[[nodiscard]] std::uint64_t picoseconds(double nanoseconds) noexcept {
    return ::fixy::saturating_narrow<std::uint64_t>(nanoseconds * 1000.0 + 0.5);
}

// Writes one line: the name of the operation and the percentiles of its
// samples.
void print_row(fixy::TextView name, bench::Report const& measured) noexcept {
    bench::print("{}  p50={} ps  p99={} ps  p99.9={} ps  max={} ps  cv={} permille\n", name,
                 picoseconds(measured.pct.p50), picoseconds(measured.pct.p99), picoseconds(measured.pct.p99_9),
                 picoseconds(measured.pct.max),
                 ::fixy::saturating_narrow<std::uint64_t>(measured.pct.cv * 1000.0 + 0.5));
}

// Writes the ratio of the median of an operation to the median of the
// reference, in thousandths.
void print_ratio(fixy::TextView name, bench::Report const& measured, bench::Report const& reference) noexcept {
    bench::print("{}  ratio to ThreadLocalRef::peek: {} permille\n", name,
                 ::fixy::saturating_narrow<std::uint64_t>(measured.pct.p50 * 1000.0 / reference.pct.p50 + 0.5));
}

}  // namespace

int main() {
    bench::elevate_priority();

    const ReferenceCell cell{};
    cell.store(std::uint64_t{3});
    // The first call claims the slot, so each sample below reads a claimed
    // slot.
    static_cast<void>(::foundation::current_thread_slot());

    // Each row takes the same barrier, so the rows differ only by the door.
    bench::Report reference = bench::run("ThreadLocalRef::peek", [&] {
        bench::clobber_memory();
        std::uint64_t const value = cell.peek();
        bench::do_not_optimize(value);
    });
    print_row("ThreadLocalRef::peek", reference);

    // The barrier makes the optimizer load the thread storage in each call.
    bench::Report slot = bench::run("current_thread_slot", [&] {
        bench::clobber_memory();
        std::uint32_t const raw = ::foundation::current_thread_slot().raw();
        bench::do_not_optimize(raw);
    });
    print_row("current_thread_slot", slot);

    bench::Report key = bench::run("current_thread_slot_key", [&] {
        bench::clobber_memory();
        std::uint32_t const raw = ::foundation::current_thread_slot_key().generation().raw();
        bench::do_not_optimize(raw);
    });
    print_row("current_thread_slot_key", key);

    // The add of a sharded counter: the cell of the thread at an offset, one
    // load, one add and one store, with no locked instruction.
    ::foundation::SlotOffset<std::uint64_t> const counter = ::foundation::mint_slot_offset<std::uint64_t>();
    bench::Report add = bench::run("own_slot_cell add", [&] {
        bench::clobber_memory();
        ::foundation::own_slot_cell(counter) += 1;
    });
    print_row("own_slot_cell add", add);

    print_ratio("current_thread_slot", slot, reference);
    print_ratio("current_thread_slot_key", key, reference);
    print_ratio("own_slot_cell add", add, reference);
    ::fixy::FixedArray<bench::Report, 4> const reports{std::move(reference), std::move(slot), std::move(key),
                                                       std::move(add)};
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
