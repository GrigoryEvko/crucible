// fixy/concurrent primitives — head-to-head ns-precision bench against
// TraceRing (the canonical reference SPSC primitive at ~5-8ns/op).
//
// What this validates:
//   1. SpscRing.try_push / try_pop hits the same single-L1-op envelope
//      (~1-3 ns p50, ~5-8 ns p99 on a pinned core) as TraceRing.try_append.
//      Same pattern (load(relaxed) + store(release) inside an
//      AtomicMonotonic wrapper); same codegen under hot-TU contract
//      semantics.
//   2. AtomicMonotonic wrapper introduces ZERO overhead vs raw atomic
//      — the AtomicMonotonic-wrapped SpscRing should be statistically
//      indistinguishable from the bespoke TraceRing's bare-atomic
//      head/tail.
//   3. AtomicSnapshot publish (~15 ns) and load (~5-10 ns) match
//      THREADING.md §10.1 published targets after the seqlock
//      AtomicMonotonic migration.
//
// fixy/concurrent has an SPSC and an MPSC ring and no MPMC ring, so this
// bench has no MPMC arm.  bench_mpsc_contention.cpp measures the MPSC
// ring.
//
// Pinning + measurement: bench_harness.h handles isolcpu pinning,
// rdtsc-derived ns timing (calibrated against steady_clock at process
// start), drift detection, bootstrap CIs.  CRUCIBLE_BENCH_CORE=N
// selects a specific core; CRUCIBLE_BENCH_HARDENING=production applies
// the full sched-FIFO + mlock + THP policy from crucible::warden.
//
// All push-only benches use a HUGE capacity (1 << 20 = 1M slots) so
// the ring never fills inside the default 100k sample run.  This
// isolates pure try_push cost from drain/reset noise.

#include <cstdint>

#include <crucible/TraceRing.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/AtomicSnapshot.h>
#include <fixy/concurrent/LaneRing.h>
#include <fixy/concurrent/SpscRing.h>
#include <foundation/SoleWriterProof.h>

#include "bench_harness.h"
#include "../test/trace_rig.h"

namespace {

using ::fixy::concurrent::AtomicSnapshot;
using ::fixy::concurrent::SpscRing;

// The owner of the SPSC rings of the bench.  It makes the proof of each side
// (the proofs of fixy/concurrent/SpscRing.h), because one thread runs both
// sides of a ring.
struct SpscBenchOwner final {
    template <class Ring>
    [[nodiscard]] static typename Ring::producer_proof producer() noexcept {
        return typename Ring::producer_proof{};
    }
    template <class Ring>
    [[nodiscard]] static typename Ring::consumer_proof consumer() noexcept {
        return typename Ring::consumer_proof{};
    }
};

// 1M-slot SPSC ring: 1M × 8B = 8 MB.  Default 100k samples ≪ 1M ⇒ no
// fill across a sample run; pure try_push cost without drain noise.
using HugeSpsc = SpscRing<std::uint64_t, (1U << 20), SpscBenchOwner>;
// 1024-slot for the round-trip (push then pop) bench — depth stays 0/1.
using SmallSpsc = SpscRing<std::uint64_t, 1024, SpscBenchOwner>;

// AtomicSnapshot payload — 8B uint64_t for the simplest-possible
// publish/load measurement (single cache line for storage_).  SnapWriter is
// its one writer, the owner of the proof of that writer.
class SnapWriter;
struct SnapPublishRole final {};
using Snap = AtomicSnapshot<std::uint64_t, ::foundation::SoleWriterProof<SnapWriter, SnapPublishRole>>;

class SnapWriter final {
public:
    // Publishes value into snapshot as its one writer.
    static void publish(Snap& snapshot, Snap::value_type const& value) noexcept {
        snapshot.publish(::foundation::SoleWriterProof<SnapWriter, SnapPublishRole>{}, value);
    }
};

// A payload of Bytes bytes, for a snapshot whose last word is full, as with 24 bytes, or holds
// a tail, as with 23 bytes.
template <std::size_t Bytes>
struct SizedPayload final {
    ::fixy::FixedArray<std::uint8_t, Bytes> bytes{};
};

// The one writer of a snapshot of a sized payload.
template <std::size_t Bytes>
class SizedWriter final {
public:
    using Payload = SizedPayload<Bytes>;
    using Snapshot = AtomicSnapshot<Payload, ::foundation::SoleWriterProof<SizedWriter, SnapPublishRole>>;

    // Publishes value into snapshot as its one writer.
    static void publish(Snapshot& snapshot, Payload const& value) noexcept {
        snapshot.publish(::foundation::SoleWriterProof<SizedWriter, SnapPublishRole>{}, value);
    }
};

// A ring of two lanes of 16 cells each.  The round trip pushes into the lane
// of the turn and receives the item, so each receive steps the turn.
// The owner of the ring of lanes of the round trip.  It mints the proof of a
// lane and the proof of the consumer (the writers of fixy/concurrent/LaneRing.h),
// because one thread pushes into each lane and pops.
struct TwoLanesOwner final {
    using Ring = ::fixy::concurrent::LaneRing<std::uint64_t, 16, ::fixy::concurrent::LaneCount{2}, TwoLanesOwner>;

    [[nodiscard]] static Ring::LaneProof lane(Ring::lane_index lane) noexcept { return Ring::LaneProof{lane}; }
    [[nodiscard]] static Ring::ConsumerProof consumer() noexcept { return Ring::ConsumerProof{}; }
};

using TwoLanes = TwoLanesOwner::Ring;

// The allocation capability of the rings and the snapshots of the rows.
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The rows of a snapshot of a sized payload.  The payloads stand in memory before the loop, so a
// wait in a row comes from the snapshot, and the turn picks one of two, so no row repeats a value.
template <std::size_t Bytes>
[[nodiscard]] bench::Report report_on_a_sized_publish(::fixy::TextView name) {
    using Writer = SizedWriter<Bytes>;
    auto box = ::fixy::mint_box<typename Writer::Snapshot>(kAlloc);
    bench::Report report{};
    box = ::fixy::with_mut(std::move(box), [name, &report](typename Writer::Snapshot& snapshot) noexcept {
        ::fixy::FixedArray<typename Writer::Payload, 2> payloads{};
        bench::do_not_optimize(payloads);
        std::uint64_t turn = 0;
        report = bench::run(name, [&] { Writer::publish(snapshot, payloads.at(::fixy::Index<2>::mask(++turn))); });
    });
    return report;
}

template <std::size_t Bytes>
[[nodiscard]] bench::Report report_on_a_sized_read(::fixy::TextView name) {
    using Writer = SizedWriter<Bytes>;
    auto box = ::fixy::mint_box<typename Writer::Snapshot>(kAlloc);
    bench::Report report{};
    box = ::fixy::with_mut(std::move(box), [name, &report](typename Writer::Snapshot& snapshot) noexcept {
        const ::fixy::TestRunnerCtx reader{::foundation::effects::testing::test()};
        report = bench::run(name, [&] {
            const auto value = snapshot.load(reader);
            bench::do_not_optimize(value);
        });
    });
    return report;
}

// The report of a row on a T of its own, made from args.  The T lives on the
// heap, and the row runs in the frame with_mut(std::move(box), body) of its
// Box, with a Ref of the T.  A report owns its samples, so it is no result of
// a frame: the body moves it into report.
template <class T, class Row, class... Args>
[[nodiscard]] bench::Report report_on(Row const& row, Args... args) {
    ::fixy::Box<T> box = ::fixy::mint_box<T>(kAlloc, args...);
    bench::Report report{};
    box = ::fixy::with_mut(std::move(box), [&row, &report](T& object) noexcept { report = row(::fixy::to(object)); });
    return report;
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();

    const bench::JsonTail json = bench::env_json();

    bench::print("=== concurrent_queues ===\n");
    bench::print("  SpscRing<uint64,1M> sizeof: {} bytes\n", sizeof(HugeSpsc));
    bench::print("  AtomicSnapshot<uint64> sizeof: {} bytes\n", sizeof(Snap));
    bench::print("\n");

    ::fixy::FixedArray<bench::Report, 15> reports{
        // ── Harness baseline: the cost of one sink ────────────────────
        // Measures the bench-loop overhead: ++i and one sink of i.  The
        // sink is an empty asm statement with no call (the sink of
        // bench_harness.h), so i stays in a register, and the row gives the
        // cost of the loop and of the increment.  Subtract this from a
        // single-call ring bench below to get the cost of the ring op.
        [&] {
            std::uint64_t i = 0;
            return bench::run("HARNESS BASELINE: do_not_optimize(++i)", [&] { bench::do_not_optimize(++i); });
        }(),

        // ── Harness baseline: clobber-only (no call, asm barrier) ─────
        // bench::clobber_memory() is asm volatile("" ::: "memory"), a
        // compiler memory barrier with no instruction.  After the barrier
        // the loop reads i from memory again, so the difference from the
        // sink baseline is the store and the load of i.
        [&] {
            std::uint64_t i = 0;
            return bench::run("HARNESS BASELINE: clobber + ++i", [&] {
                ++i;
                bench::clobber_memory();
            });
        }(),

        // ── SpscRing: pure push (huge cap, never fills) ───────────────
        report_on<HugeSpsc>([&](auto const ring) {
            std::uint64_t i = 0;
            HugeSpsc::ProducerPosition producer = ring->open_producer(SpscBenchOwner::producer<HugeSpsc>());
            return bench::run("spsc_ring.try_push (huge cap, no drain)", [&] {
                const bool ok = ring->try_push_proven(SpscBenchOwner::producer<HugeSpsc>(), producer, ++i);
                bench::do_not_optimize(ok);
            });
        }),

        // ── SpscRing: BATCHED push+pop pair (per-item amortized) ──────
        // Push 64 items into ring, immediately pop 64 items out.  Keeps
        // the ring at depth 0/64 so every iteration does FULL work
        // (no degenerate ring-full early-returns).  Per-item cost =
        // (whole_batch_ns / 2) / 64 — divides by 2 because each
        // iteration does push+pop, then by 64 for per-item.
        //
        // Codegen on this AMD Ryzen 9 5950X (Zen 3, AVX2-only):
        // memcpy of 64×8B = 512B vectorizes to 16 × VMOVDQA ymm
        // (AVX2, 256-bit, 32B per store) — verified by objdump.
        // Zen 3's L1d store-buffer absorbs ~1 store/cycle issue, so
        // 16 stores ≈ 16 cycles ≈ 3.5ns per direction.  Round-trip
        // total ≈ 7ns memcpy + 6 atomics (~1.3ns) + harness overhead
        // (~5ns) ≈ 13-15ns measured.  Per-item ≈ 0.117ns.
        // (Zen 4+ would emit AVX-512 ZMM stores; this CPU does not.)
        report_on<HugeSpsc>([&](auto const ring) {
            alignas(64) static ::fixy::FixedArray<std::uint64_t, 64> tx{};
            alignas(64) auto rx = ::fixy::mint_keyed(::fixy::fixed_array_owner<std::uint64_t, 64>);
            for (::fixy::Index<64> const index : tx.indices())
                tx.set(index, index.raw());
            HugeSpsc::ProducerPosition producer = ring->open_producer(SpscBenchOwner::producer<HugeSpsc>());
            HugeSpsc::ConsumerPosition consumer = ring->open_consumer(SpscBenchOwner::consumer<HugeSpsc>());
            return bench::run("spsc_ring.{try_push_batch,try_pop_batch}<64> round-trip", [&] {
                const std::size_t np =
                    ring->try_push_batch_proven(SpscBenchOwner::producer<HugeSpsc>(), producer, tx.view());
                const std::size_t nc = rx.with_mut([&ring, &consumer](auto run) noexcept {
                    return ring->try_pop_batch_proven(SpscBenchOwner::consumer<HugeSpsc>(), consumer, std::move(run));
                });
                bench::do_not_optimize(np);
                bench::do_not_optimize(nc);
            });
        }),

        // ── SpscRing: pure pop (pre-filled, never empties) ────────────
        report_on<HugeSpsc>([&](auto const ring) {
            // Pre-fill enough so 100k pops don't drain — push 200k.
            HugeSpsc::ProducerPosition producer = ring->open_producer(SpscBenchOwner::producer<HugeSpsc>());
            for (std::uint64_t i = 0; i < 200000; ++i) {
                static_cast<void>(ring->try_push_proven(SpscBenchOwner::producer<HugeSpsc>(), producer, i));
            }
            HugeSpsc::ConsumerPosition consumer = ring->open_consumer(SpscBenchOwner::consumer<HugeSpsc>());
            return bench::run("spsc_ring.try_pop (pre-filled)", [&] {
                auto v = ring->try_pop_proven(SpscBenchOwner::consumer<HugeSpsc>(), consumer);
                bench::do_not_optimize(v);
            });
        }),

        // ── SpscRing: round-trip push+pop (depth stays 0/1) ───────────
        report_on<SmallSpsc>([&](auto const ring) {
            std::uint64_t i = 0;
            SmallSpsc::ProducerPosition producer = ring->open_producer(SpscBenchOwner::producer<SmallSpsc>());
            SmallSpsc::ConsumerPosition consumer = ring->open_consumer(SpscBenchOwner::consumer<SmallSpsc>());
            return bench::run("spsc_ring round-trip (push+pop)", [&] {
                static_cast<void>(ring->try_push_proven(SpscBenchOwner::producer<SmallSpsc>(), producer, ++i));
                auto v = ring->try_pop_proven(SpscBenchOwner::consumer<SmallSpsc>(), consumer);
                bench::do_not_optimize(v);
            });
        }),

        // ── AtomicSnapshot: publish (writer-only) ─────────────────────
        report_on<Snap>([&](auto const snap) {
            std::uint64_t i = 0;
            return bench::run("atomic_snapshot.publish", [&] { SnapWriter::publish(*snap, ++i); });
        }),

        // ── AtomicSnapshot: load (reader-only, no writer) ─────────────
        report_on<Snap>(
            [&](auto const snap) {
                // The load spins with no exit while a write is in flight, so
                // it takes a context that owns Div.
                const ::fixy::TestRunnerCtx reader{::foundation::effects::testing::test()};
                return bench::run("atomic_snapshot.load (uncontended)", [&] {
                    const auto v = snap->load(reader);
                    bench::do_not_optimize(v);
                });
            },
            std::uint64_t{42}),

        // ── AtomicSnapshot: try_load fast path ────────────────────────
        report_on<Snap>(
            [&](auto const snap) {
                return bench::run("atomic_snapshot.try_load (uncontended)", [&] {
                    auto v = snap->try_load();
                    bench::do_not_optimize(v);
                });
            },
            std::uint64_t{42}),

        // ── Reference: TraceRing try_append (existing reference bench) ─
        // Same body shape as bench_trace_ring.cpp's "ring.try_append
        // (+reset-on-full, const entry)" — periodic reset on full keeps
        // the bench from saturating; tail samples include reset cost.
        report_on<crucible::test::OpenRing>([&](auto const ring) {
            crucible::TraceRing::Entry e{};
            e.schema_hash = crucible::SchemaHash{0xABCDEF};
            // The entry passes the trust ladder one time before the loop.
            return crucible::test::with_test_entry(e, [&](crucible::TraceRing::ValidatedEntry validated) {
                return bench::run("trace_ring.try_append (reference, +reset-on-full)", [&] {
                    const bool ok = ring->try_append(validated);
                    bench::do_not_optimize(ok);
                    if (!ok) ring->reset();
                });
            });
        }),

        // ── LaneRing: round trip on one thread (depth stays 0/1) ──────
        // Each sample pushes into the lane of the turn and receives the
        // item: one push of an SPSC lane, one deferred pop, and the step of
        // the turn.  The turn takes the two lanes in turn, so the lane of a
        // sample is the low bit of its count.
        report_on<TwoLanes>([&](auto const ring) {
            std::uint64_t i = 0;
            TwoLanes::LaneProducer first = ring->open_lane(TwoLanesOwner::lane(TwoLanes::lane_index::mask(0)));
            TwoLanes::LaneProducer second = ring->open_lane(TwoLanesOwner::lane(TwoLanes::lane_index::mask(1)));
            return bench::run("lane_ring round-trip (push to the lane of the turn + try_receive)", [&] {
                ++i;
                static_cast<void>(ring->try_push(i % 2 == 1 ? first : second, i));
                auto v = ring->try_receive(TwoLanesOwner::consumer());
                bench::do_not_optimize(v);
            });
        }),

        // ── AtomicSnapshot: a last word with a tail, beside a full one ─
        report_on_a_sized_publish<23>("atomic_snapshot.publish of 23 bytes"),
        report_on_a_sized_publish<24>("atomic_snapshot.publish of 24 bytes"),
        report_on_a_sized_read<23>("atomic_snapshot.load of 23 bytes (uncontended)"),
        report_on_a_sized_read<24>("atomic_snapshot.load of 24 bytes (uncontended)"),
    };

    bench::emit_reports_text(reports.view());

    // ── Comparisons (the headline result) ─────────────────────────────
    bench::print("\n=== compare ===\n");

    // Index map:
    //   [0] Harness baseline: do_not_optimize(++i)      ← bench overhead
    //   [1] Harness baseline: clobber + ++i             ← pure compiler-fence
    //   [2] spsc_ring.try_push (single, huge cap)
    //   [3] spsc_ring.{try_push_batch,try_pop_batch}<64> round-trip
    //   [4] spsc_ring.try_pop (pre-filled)
    //   [5] spsc_ring round-trip (push+pop)
    //   [6] atomic_snapshot.publish
    //   [7] atomic_snapshot.load (uncontended)
    //   [8] atomic_snapshot.try_load (uncontended)
    //   [9] trace_ring.try_append (reference, +reset-on-full)
    //   [10] lane_ring round-trip (push to the lane of the turn + try_receive)

    // Headline #1: actual ring cost = single-push p50 - harness overhead p50.
    // The sink makes no call, so the overhead is the loop and the increment.
    bench::print("\n[spsc_ring.try_push] vs [HARNESS BASELINE do_not_optimize]:\n");
    bench::compare(reports.at(::fixy::index<2>()), reports.at(::fixy::index<0>())).print_text();

    // Headline #2: SpscRing vs TraceRing — SpscRing is FASTER (no
    // parallel-array writes, no prefetches, no slot-mask compute).
    bench::print("\n[spsc_ring.try_push] vs [trace_ring.try_append]:\n");
    bench::compare(reports.at(::fixy::index<2>()), reports.at(::fixy::index<9>())).print_text();

    // Headline #3: per-item batched cost vs per-item single-call cost.
    // batch[3] reports WHOLE-BATCH-PUSH-AND-POP time for 64 items each
    // way; per-item-push ≈ batch_p50 / (2 × 64).
    bench::print("\n[spsc_ring batch<64> push+pop round-trip] vs [single try_push]:\n");
    bench::compare(reports.at(::fixy::index<3>()), reports.at(::fixy::index<2>())).print_text();

    // Headline #4: AtomicSnapshot.load vs publish.
    bench::print("\n[atomic_snapshot.load] vs [atomic_snapshot.publish]:\n");
    bench::compare(reports.at(::fixy::index<7>()), reports.at(::fixy::index<6>())).print_text();

    // Bootstrap CIs on the headline percentiles + batched per-item.
    bench::print("\n=== confidence intervals (95%) ===\n");
    {
        const auto ci = reports.at(::fixy::index<0>()).ci(0.50);
        bench::print("  HARNESS BASELINE p50: [{}, {}] ns\n", ::fixy::Fixed<2>{ci.lo}, ::fixy::Fixed<2>{ci.hi});
    }
    {
        const auto ci = reports.at(::fixy::index<2>()).ci(0.50);
        bench::print("  spsc_ring.try_push p50: [{}, {}] ns\n", ::fixy::Fixed<2>{ci.lo}, ::fixy::Fixed<2>{ci.hi});
    }
    {
        const auto ci = reports.at(::fixy::index<2>()).ci(0.99);
        bench::print("  spsc_ring.try_push p99: [{}, {}] ns\n", ::fixy::Fixed<2>{ci.lo}, ::fixy::Fixed<2>{ci.hi});
    }
    {
        const auto ci = reports.at(::fixy::index<3>()).ci(0.50);
        // round-trip = push 64 + pop 64.  Per-item-push ≈ ci / (2×64).
        bench::print("  spsc_ring batch<64> push+pop round-trip p50: [{}, {}] ns (per-item ≈ {} ns)\n",
                     ::fixy::Fixed<2>{ci.lo}, ::fixy::Fixed<2>{ci.hi}, ::fixy::Fixed<3>{ci.lo / 128.0});
    }
    {
        const auto ci = reports.at(::fixy::index<9>()).ci(0.50);
        bench::print("  trace_ring.try_append p50: [{}, {}] ns\n", ::fixy::Fixed<2>{ci.lo}, ::fixy::Fixed<2>{ci.hi});
    }

    bench::emit_reports_json(reports.view(), json);
    return 0;
}
