// MetaLog SPSC buffer — per-sample tail-latency benchmark.
//
// TensorMeta is 168 B (2×64 B size/stride arrays + 24 B extended fields
// + 16 B core fields); 1 M entries ≈ 168 MB backing, which exercises
// warden::Hardening's huge_hint path when `CRUCIBLE_BENCH_HARDENING=
// production` or `cloud_vm`. MetaLog self-registers the region with
// the HotRegionRegistry, so bench::Run(...)·hardening(p) mlocks and
// MADV_HUGEPAGE's it automatically for the measured runs below.
//
// Typical numbers on Alder Lake + 4.8 GHz:
//   try_append(n=1..3)  p50 ≈ 8-20 ns   (auto-batch amortizes rdtsc overhead)
//   try_append(n=8)     p50 ≈ 50-100 ns (memcpy dominates; 8×168 B = 1344 B)
//
// Build & run:
//   cmake --preset bench && cmake --build --preset bench -j$(nproc)
//   ./build-bench/bench/bench_meta_log
//   CRUCIBLE_BENCH_HARDENING=production ./build-bench/bench/bench_meta_log

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>

#include <crucible/MetaLog.h>

#include "bench_harness.h"
#include "../test/trace_rig.h"

using crucible::DeviceType;
using crucible::external_data_ptr;
using crucible::MetaLog;
using crucible::ScalarType;
using crucible::TensorMeta;

namespace {

// The allocation capability of each log of the rows.
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The storage whose address each descriptor of a shape holds as its data
// pointer.  The log copies the descriptor and never reads the storage.
::fixy::FixedArray<std::byte, 64> g_storage_2d{};
::fixy::FixedArray<std::byte, 64> g_storage_4d{};

// The owner of the one writer of the row of the publish, which makes its proof
// (the proof of the one writer of foundation/SoleWriterProof.h).
struct PublishOwner final {
    struct Role final {};
    using Proof = ::fixy::SoleWriterProof<PublishOwner, Role>;
    [[nodiscard]] static constexpr Proof proof() noexcept { return {}; }
};

// Writes one lap of records into the log, then empties it.  A log makes the
// pages of its ring resident ahead of the head only through the provisioner
// of the background, which these rows have not.  After the lap, each page of
// the ring has a frame, so a row measures the append into resident pages, as
// the record path does behind the provisioner.  Complexity: one append for
// each slot of the ring.
void write_one_lap(crucible::test::OpenLog& log) {
    const ::fixy::FixedArray<TensorMeta, 1> one{TensorMeta{}};
    while (log.try_append(crucible::mint_meta_run(one.view())).is_valid()) {}
    log.reset();
}

// Releases each record of the log, as a drain of the background does.  The
// drain is cold and out of line, so the loop of a row holds only the append
// and the count of the calls, and the inlined code of a release changes no
// code of the measured loop.
CRUCIBLE_COLD void release_each_record(crucible::test::OpenLog& log) { log.release_to(log.total_produced()); }

// The report of a row on a log of its own.  The log is on the heap, and the
// row runs in the frame with_mut(std::move(log_box), body) of its Box, with a
// Ref of the log.  A report owns its samples, so it is no result of a frame:
// the body moves it into report.  The log holds one lap of resident pages
// before the row (write_one_lap).
template <class Row>
[[nodiscard]] bench::Report report_on_log(Row const& row) {
    ::fixy::Box<crucible::test::OpenLog> log_box = ::fixy::mint_box<crucible::test::OpenLog>(kAlloc);
    bench::Report report{};
    log_box = ::fixy::with_mut(std::move(log_box), [&row, &report](crucible::test::OpenLog& log) noexcept {
        write_one_lap(log);
        report = row(::fixy::to(log));
    });
    return report;
}

// The report of a row on a new log with no lap before it: the first appends
// take the first-touch fault of each page past the two segments that the
// constructor made resident, as a record path does when its provisioner is
// late.
template <class Row>
[[nodiscard]] bench::Report report_on_new_log(Row const& row) {
    ::fixy::Box<crucible::test::OpenLog> log_box = ::fixy::mint_box<crucible::test::OpenLog>(kAlloc);
    bench::Report report{};
    log_box = ::fixy::with_mut(
        std::move(log_box), [&row, &report](crucible::test::OpenLog& log) noexcept { report = row(::fixy::to(log)); });
    return report;
}

}  // namespace

// Realistic 2D float tensor (linear / matmul input).
[[nodiscard]] static TensorMeta make_meta_2d(int64_t dim0, int64_t dim1) noexcept {
    const ::fixy::FixedArray<crucible::TensorDim, 2> sizes{crucible::tensor_dim(dim0), crucible::tensor_dim(dim1)};
    const ::fixy::FixedArray<crucible::TensorDim, 2> strides{crucible::tensor_dim(dim1), crucible::tensor_dim(1)};
    TensorMeta m{};
    m.set_shape(
        crucible::mint_tensor_shape(crucible::TensorSizes{sizes.view()}, crucible::TensorStrides{strides.view()})
            .expect("a shape of rank 2"));
    m.dtype = ScalarType::Float;
    m.device_type = DeviceType::CUDA;
    m.device_idx = 0;
    m.data_ptr = external_data_ptr(static_cast<void*>(&g_storage_2d));
    return m;
}

// 4D NCHW tensor (conv input/weight).
[[nodiscard]] static TensorMeta make_meta_4d(int64_t n, int64_t c, int64_t h, int64_t w) noexcept {
    const ::fixy::FixedArray<crucible::TensorDim, 4> sizes{crucible::tensor_dim(n), crucible::tensor_dim(c),
                                                           crucible::tensor_dim(h), crucible::tensor_dim(w)};
    const ::fixy::FixedArray<crucible::TensorDim, 4> strides{
        crucible::tensor_dim(c * h * w), crucible::tensor_dim(h * w), crucible::tensor_dim(w), crucible::tensor_dim(1)};
    TensorMeta m{};
    m.set_shape(
        crucible::mint_tensor_shape(crucible::TensorSizes{sizes.view()}, crucible::TensorStrides{strides.view()})
            .expect("a shape of rank 4"));
    m.dtype = ScalarType::Float;
    m.device_type = DeviceType::CUDA;
    m.device_idx = 0;
    m.data_ptr = external_data_ptr(static_cast<void*>(&g_storage_4d));
    return m;
}

// ── Baselines: pure memcpy to advancing destination ───────────
//
// These show the lower bound of try_append — the ring's producer
// does (at minimum) one memcpy + two atomic ops. Comparing
// try_append against memcpy isolates the SPSC overhead.  The rows copy
// with the memcpy of the C library into raw storage, as the hardware sees
// it, so they stay raw.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[raw-memcpy-tensormeta]: a raw memcpy of TensorMeta is the floor reference of try_append")
namespace {

[[nodiscard]] bench::Report memcpy_one_to_advancing_dst() {
    // 64 B-aligned scratch. aligned_alloc gives raw storage; run
    // each NSDMI via placement-new so the bytes are well-defined
    // before we memcpy over them (kills -Wclass-memaccess).
    constexpr uint32_t kBuf = 4096;
    auto buf = static_cast<TensorMeta*>(std::aligned_alloc(64, kBuf * sizeof(TensorMeta)));
    for (uint32_t i = 0; i < kBuf; ++i)
        ::new(&buf[i]) TensorMeta{};
    const TensorMeta src = make_meta_2d(64, 768);
    uint32_t pos = 0;
    auto r = bench::run("memcpy(168B)  to advancing dst", [&] {
        std::memcpy(&buf[pos & (kBuf - 1)], &src, sizeof(TensorMeta));
        bench::do_not_optimize(buf[pos & (kBuf - 1)]);
        ++pos;
    });
    std::free(buf);
    return r;
}

[[nodiscard]] bench::Report memcpy_three_to_advancing_dst() {
    constexpr uint32_t kBuf = 4096;
    auto buf = static_cast<TensorMeta*>(std::aligned_alloc(64, kBuf * sizeof(TensorMeta)));
    for (uint32_t i = 0; i < kBuf; ++i)
        ::new(&buf[i]) TensorMeta{};
    const TensorMeta src[3] = {make_meta_2d(64, 768), make_meta_2d(768, 768), make_meta_2d(64, 768)};
    uint32_t pos = 0;
    auto r = bench::run("memcpy(504B)  to advancing dst", [&] {
        const uint32_t p = pos & (kBuf - 4);  // leave room for 3 entries
        std::memcpy(&buf[p], src, 3 * sizeof(TensorMeta));
        bench::do_not_optimize(buf[p]);
        ++pos;
    });
    std::free(buf);
    return r;
}

[[nodiscard]] bench::Report memcpy_one_to_same_dst() {
    // Same-destination memcpy — hot in L1, theoretical minimum.
    // Gives the compiler's best case for 168 B store.
    const TensorMeta src = make_meta_2d(64, 768);
    TensorMeta dst{};
    return bench::run("memcpy(168B)  same dst (L1)", [&] {
        std::memcpy(&dst, &src, sizeof(TensorMeta));
        bench::do_not_optimize(dst);
    });
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() {
    bench::print_system_info();
    bench::elevate_priority();

    const bench::JsonTail json = bench::env_json();

    bench::print("=== meta_log ===\n");
    bench::print("  TensorMeta size: {} bytes (expect 168)\n", sizeof(TensorMeta));
    bench::print("  MetaLog capacity: {} entries (~{} MB)\n\n", MetaLog::DEFAULT_CAPACITY,
                 MetaLog::DEFAULT_BUDGET.raw() / (1024 * 1024));

    // Reusable test data in stack-frame storage. MetaLog::try_append
    // copies the records of its View into the log, so the source lives only
    // for the call.
    const ::fixy::FixedArray<TensorMeta, 1> meta1{make_meta_2d(64, 768)};
    const ::fixy::FixedArray<TensorMeta, 2> meta2{make_meta_2d(64, 768), make_meta_2d(768, 768)};
    const ::fixy::FixedArray<TensorMeta, 3> meta3{make_meta_2d(64, 768), make_meta_2d(768, 768), make_meta_2d(64, 768)};
    const ::fixy::FixedArray<TensorMeta, 8> meta8{
        make_meta_4d(32, 64, 56, 56), make_meta_4d(64, 64, 3, 3),    make_meta_4d(1, 64, 1, 1),
        make_meta_4d(32, 64, 56, 56), make_meta_4d(32, 128, 28, 28), make_meta_4d(128, 64, 3, 3),
        make_meta_4d(1, 128, 1, 1),   make_meta_4d(32, 128, 28, 28),
    };

    // ── Producer-side latency (+reset-on-full) ────────────────────────
    //
    // The body calls try_append(n) and resets the log when full. Same
    // trade-off documented in bench_trace_ring: p99.9 / max include
    // occasional reset costs (one atomic store + bookkeeping), which
    // dominates tail but not p50. MetaLog at 1 M capacity and n metas
    // per call saturates after ~(1M / n) calls, so reset fires
    // infrequently (1×/~333 k at n=3).
    //
    // All four buffers live heap-side; MetaLog's 168 MB allocation
    // would blow the stack.
    ::fixy::FixedArray<bench::Report, 11> reports{
        report_on_log([&](auto const log) {
            return bench::run("try_append(1 meta  = 168B)", [&] {
                auto idx = log->try_append(crucible::mint_meta_run(meta1.view()));
                bench::do_not_optimize(idx);
                if (!idx.is_valid()) log->reset();
            });
        }),
        report_on_log([&](auto const log) {
            return bench::run("try_append(2 metas = 336B)", [&] {
                auto idx = log->try_append(crucible::mint_meta_run(meta2.view()));
                bench::do_not_optimize(idx);
                if (!idx.is_valid()) log->reset();
            });
        }),
        report_on_log([&](auto const log) {
            return bench::run("try_append(3 metas = 504B)", [&] {
                auto idx = log->try_append(crucible::mint_meta_run(meta3.view()));
                bench::do_not_optimize(idx);
                if (!idx.is_valid()) log->reset();
            });
        }),
        report_on_log([&](auto const log) {
            return bench::run("try_append(8 metas = 1344B)", [&] {
                auto idx = log->try_append(crucible::mint_meta_run(meta8.view()));
                bench::do_not_optimize(idx);
                if (!idx.is_valid()) log->reset();
            });
        }),
        // The first lap of a new log with no provisioner: the tail holds
        // each first-touch fault of a page.
        report_on_new_log([&](auto const log) {
            return bench::run("try_append(3 metas) first lap, no provisioner", [&] {
                auto idx = log->try_append(crucible::mint_meta_run(meta3.view()));
                bench::do_not_optimize(idx);
                if (!idx.is_valid()) log->reset();
            });
        }),

        // ── Throughput: sustained fill with batch drain ───────────────
        //
        // Drain every 50 k calls (imitates background thread batch
        // drain). Amortizes the tail-store cost across many appends.
        // Inner counter stays a local to avoid atomic-store pollution
        // of the measurement.
        report_on_log([&](auto const log) {
            uint32_t since_drain = 0;
            constexpr uint32_t kD = 50000;
            return bench::run("throughput (3 metas/call, drain/50k)", [&] {
                auto idx = log->try_append(crucible::mint_meta_run(meta3.view()));
                bench::do_not_optimize(idx);
                if (++since_drain >= kD) [[unlikely]] {
                    release_each_record(*log);
                    since_drain = 0;
                }
            });
        }),

        // ── Raw atomics (floor for ordering cost) ─────────────────────
        // The head of the log is private, so the row reads a counter of the
        // same type.
        [&] {
            auto counter = ::fixy::mint_atomic_monotonic<uint64_t, PublishOwner::Proof>(0);
            return bench::run("head.peek_relaxed", [&] {
                auto h = counter.peek_relaxed(PublishOwner::proof());
                bench::do_not_optimize(h);
            });
        }(),
        // Only the log makes the proof of its head, so the row publishes a
        // counter of the same type with a writer of its own.
        [&] {
            auto counter = ::fixy::mint_atomic_monotonic<uint64_t, PublishOwner::Proof>(0);
            uint64_t v = 0;
            return bench::run("head.advance_sole_writer_from (release)", [&] {
                counter.advance_sole_writer_from(PublishOwner::proof(), v, v + 1);
                ++v;
                bench::mark_changed(v);
            });
        }(),

        // The memcpy floors (the MEASURE region above).
        memcpy_one_to_advancing_dst(),
        memcpy_three_to_advancing_dst(),
        memcpy_one_to_same_dst(),
    };

    bench::emit_reports_text(reports.view());

    // A/B compare — head.load vs head.store: one relaxed load vs one
    // release store. On x86 both compile to a single MOV after CPU
    // store-buffer commit; the release on store adds no extra
    // instruction but may exhibit cache-line contention differences
    // when the consumer is reading. Statistically indistinguishable
    // on a single-threaded bench.
    bench::print("\n=== compare ===\n");
    bench::compare(reports.at(::fixy::index<5>()), reports.at(::fixy::index<6>())).print_text();

    // 95% bootstrap CI on the n=3 producer-side p99 — the most common
    // workload shape (2 inputs + 1 output → 3 meta slots per op).
    const bench::Report& producer_three = reports.at(::fixy::index<2>());
    const auto ci99 = producer_three.ci(0.99);
    bench::print("  {}  p99 95% CI: [{}, {}] ns\n", producer_three.name.view(), ::fixy::Fixed<2>{ci99.lo},
                 ::fixy::Fixed<2>{ci99.hi});

    bench::emit_reports_json(reports.view(), json);
    return 0;
}
