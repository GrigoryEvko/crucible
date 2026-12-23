// One object on the heap, from its source to its end: a take of the storage, a
// copy of the source into it, a read of one word, and the release.
//
// Rows
//   Each row gives the mean of one object in a window of kBatch objects, for an
//   object of 16, 64, 256 and 1,024 bytes.
//   frame      the object lies in the frame, with no allocator: the copy, the
//              read and the loop.  Each other row does this work too, so this
//              row is their floor, and the rest of a row is its allocator
//   hearth     mint_box of the base from the source, the read through the Box,
//              and the end of the Box.  The unit holds the pop and the push of
//              the bin (the path of foundation/core/Storage.h), so the copy
//              lies between them
//   mimalloc, jemalloc, glibc
//              malloc, memcpy and free, as code in C has it: the pinned
//              mimalloc 3.7.0, the pinned jemalloc 5.4.0 and the C library of
//              the host.  Each malloc and each free is a call
//
// Sameness
//   Each side reads the same source, whose bytes the sink changes before each
//   object, so no copy leaves the loop.  The sink also changes the object
//   between the copy and the read, so each side writes each byte and loads the
//   word from the storage.  No side tests a null pointer: the base has none, and
//   a reference would pay for the test.  The bins, caches and lists of each
//   allocator are warm, because each object ends before the next one starts.  The
//   source starts on a cache line: a source that does not start on 32 bytes makes
//   a copy of 1,024 bytes up to 45 % slower, on each side.
//
// Command
//   python3 utils/bin/loop bench bench_alloc_objects

#include <fixy/Core.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

// After the harness: the C headers of a reference must not come before the
// headers of the base that the harness includes.
#include "bench_alloc_reference_calls.h"

namespace {

namespace core = ::foundation::core;

// The objects of one window and the windows of one row (the rows).
constexpr std::size_t kBatch = 1024;
constexpr std::size_t kSamples = 2048;

// An object of Bytes bytes, a whole count of words.
template <std::size_t Bytes>
struct CopiedObject final {
    static constexpr std::size_t kWords = Bytes / sizeof(std::uint64_t);
    core::FixedArray<std::uint64_t, kWords> words{};
};

// The read of a row: the last word of the object, after the sink changed the
// object (the sameness).
template <std::size_t Bytes>
[[nodiscard, gnu::always_inline]] inline std::uint64_t read_last_word(CopiedObject<Bytes>& object) noexcept {
    bench::mark_changed(object);
    return object.words.at(core::index<CopiedObject<Bytes>::kWords - 1>());
}

// The sides of the rows.  Each one makes the object from the source, reads it
// and ends it.
struct FrameSide {
    template <std::size_t Bytes>
    [[nodiscard, gnu::always_inline]] static std::uint64_t use_copy(CopiedObject<Bytes> const& source) noexcept {
        CopiedObject<Bytes> object = source;
        return read_last_word(object);
    }
};

struct HearthSide {
    template <std::size_t Bytes>
    [[nodiscard, gnu::always_inline]] static std::uint64_t use_copy(CopiedObject<Bytes> const& source) noexcept {
        core::Box<CopiedObject<Bytes>> box =
            core::mint_box<CopiedObject<Bytes>>(::foundation::effects::testing::test().alloc, source);
        return read_last_word(*box);
    }
};

template <class Calls>
struct ReferenceSide {
    template <std::size_t Bytes>
    [[nodiscard, gnu::always_inline]] static std::uint64_t use_copy(CopiedObject<Bytes> const& source) noexcept {
        return bench::reference::use_copy_of<Calls>(
            source, [](CopiedObject<Bytes>& object) noexcept { return read_last_word(object); });
    }
};

// The body of a row: one window of kBatch objects of one side.
template <class Side, std::size_t Bytes>
struct ObjectLoop {
    alignas(64) CopiedObject<Bytes> source{};
    std::uint64_t sum = 0;

    [[gnu::always_inline]] void operator()() noexcept {
        std::uint64_t total = sum;
        for (std::size_t turn = 0; turn < kBatch; ++turn) {
            bench::mark_changed(source);
            total += Side::template use_copy<Bytes>(source);
        }
        sum = total;
    }
};

// The reports of the sides for each size: five sides and four sizes.
using RowReports = ::fixy::FixedList<bench::Report, 5 * 4>;

// Runs the row of one side and one size, prints it, and keeps its report.
template <class Side, std::size_t Bytes>
void run_row(RowReports& reports, fixy::TextView side) {
    ObjectLoop<Side, Bytes> loop{};
    bench::Run run{bench::format_name("{} object of {} bytes", side, Bytes)};
    bench::Report report = per_operation(run.batch(1).samples(kSamples).measure(loop), core::ElementCount{kBatch});
    bench::do_not_optimize(loop.sum);
    auto const picoseconds = [](double nanoseconds) noexcept {
        return fixy::saturating_narrow<std::uint64_t>(nanoseconds * 1000.0 + 0.5);
    };
    bench::print("  {}  {} bytes  p50={} ps  p99={} ps  max={} ps  cv={} permille\n", side, Bytes,
                 picoseconds(report.pct.p50), picoseconds(report.pct.p99), picoseconds(report.pct.max),
                 fixy::saturating_narrow<std::uint64_t>(report.pct.cv * 1000.0 + 0.5));
    bench::add_report(reports, std::move(report));
}

// The rows of each side for one size, side by side in time.
template <std::size_t Bytes>
void run_size(RowReports& reports) {
    run_row<FrameSide, Bytes>(reports, "frame   ");
    run_row<HearthSide, Bytes>(reports, "hearth  ");
#if defined(CRUCIBLE_BENCH_MIMALLOC)
    run_row<ReferenceSide<bench::reference::MimallocCalls>, Bytes>(reports, "mimalloc");
#endif
#if defined(CRUCIBLE_BENCH_JEMALLOC)
    run_row<ReferenceSide<bench::reference::JemallocCalls>, Bytes>(reports, "jemalloc");
#endif
    run_row<ReferenceSide<bench::reference::GlibcCalls>, Bytes>(reports, "glibc   ");
}

int run_bench() {
    bench::elevate_priority();
    bench::print("=== alloc_objects: take, copy, read and release of one object, the mean in a window of {} objects\n",
                 kBatch);
    RowReports reports{};
    run_size<16>(reports);
    run_size<64>(reports);
    run_size<256>(reports);
    run_size<1024>(reports);
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}

}  // namespace

int main() { return run_bench(); }
