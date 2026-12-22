// What the descriptor zeroing costs, and which half of it is removable.
//
// The recording kernel of an operator with an exact bound puts a list of
// Capacity descriptors on its stack per intercepted operation, and then fills
// the descriptors it needs.  (A kernel with no exact bound takes its
// descriptors from the record stack of the Vigil.)  Two separate zeroings
// happen on that path and only one of them can be taken away:
//
//   1. Default-construction of the descriptor array.  TensorDimArray holds
//      `int64_t lanes_[kMaxTensorNDim]{}` (TensorMeta.h) and TensorMeta gives
//      `sizes` and `strides` non-static data-member initialisers, so a
//      descriptor zeroes itself whenever it is default-constructed.  The
//      holder's own braces are not what causes this and removing them
//      removes nothing.  Scenario A prices it per descriptor count.
//
//   2. A second `meta = {}` on each descriptor that is about to be filled.
//      This one is redundant with (1) for every slot that gets filled, and
//      it is the single plausibly-removable zero on the path.  Scenario B
//      prices it alone.
//
// Why the tail lanes are zeroed at all: not for the background dimension
// hash, which reduces under a prefix mask and never reads past ndim, but for
// Serialize.h's write_meta, which writes `sizeof(m.sizes)` verbatim to the
// wire.  A wire format reader is the constraint, so (1) cannot be dropped
// without changing that format.
//
// This translation unit names TensorMeta.h and no recording header, so its
// numbers do not move when the recording path is rewritten.  It needs no
// symbol from the library either, which is what let it be measured while
// that rewrite was mid-flight.

#include <crucible/TensorMeta.h>

#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

// The reports of the eight rows of scenario A and of the row of scenario B.
using RowReports = ::fixy::FixedList<bench::Report, 9>;

// Scenario A: default-construct Count descriptors, which is the zeroing the
// non-static data-member initialisers perform.
template <std::size_t Count>
void construct() noexcept {
    ::fixy::FixedArray<crucible::TensorMeta, Count> metas{};
    bench::keep_in_memory(metas);
}

}  // namespace

// The raw floor of scenario A: the same descriptors in a C array.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[array-descriptors-raw]: a C array of descriptors is the raw floor of the zeroing of scenario A")
namespace {

template <std::size_t Count>
void construct_c_array() noexcept {
    crucible::TensorMeta metas[Count]{};
    bench::keep_in_memory(metas);
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// Prints the line of one row of Descriptors descriptors, and keeps its report
// for the JSON tail.
template <std::size_t Descriptors>
    requires(Descriptors > 0)
void keep_row(RowReports& reports, bench::Report measured) noexcept {
    bench::print("{} p50={}  p99={}  p99.9={}  max={}  per-descriptor={}  cv={}%\n",
                 ::fixy::Padded<44, ::fixy::Align::Left>{measured.name.view()}, ::fixy::Fixed<2, 7>{measured.pct.p50},
                 ::fixy::Fixed<2, 7>{measured.pct.p99}, ::fixy::Fixed<2, 7>{measured.pct.p99_9},
                 ::fixy::Fixed<2, 8>{measured.pct.max},
                 ::fixy::Fixed<2, 6>{measured.pct.p50 / static_cast<double>(Descriptors)},
                 ::fixy::Fixed<1, 5>{measured.pct.cv * 100.0});
    bench::add_report(reports, std::move(measured));
}

}  // namespace

int main() {
    bench::print("descriptor zeroing, sizeof(TensorMeta)={}, times in nanoseconds\n\n", sizeof(crucible::TensorMeta));
    RowReports reports{};
    keep_row<1>(reports, bench::run("A: default-construct 1 descriptor", construct<1>));
    keep_row<3>(reports, bench::run("A: default-construct 3 descriptors", construct<3>));
    keep_row<8>(reports, bench::run("A: default-construct 8 descriptors", construct<8>));
    keep_row<32>(reports, bench::run("A: default-construct 32 descriptors", construct<32>));
    keep_row<1>(reports, bench::run("A raw: C array of 1 descriptor", construct_c_array<1>));
    keep_row<3>(reports, bench::run("A raw: C array of 3 descriptors", construct_c_array<3>));
    keep_row<8>(reports, bench::run("A raw: C array of 8 descriptors", construct_c_array<8>));
    keep_row<32>(reports, bench::run("A raw: C array of 32 descriptors", construct_c_array<32>));
    // Scenario B: the redundant second zero on one already-live descriptor.
    crucible::TensorMeta meta{};
    bench::keep_in_memory(meta);
    keep_row<1>(reports, bench::run("B: redundant second zero, 1 descriptor", [&meta] {
                    meta = {};
                    bench::keep_in_memory(meta);
                }));
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
