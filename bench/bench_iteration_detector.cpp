// IterationDetector::check() — the hot path called once per drained op
// on the background thread.
//
// Target: ≤1.2 ns/op in steady state (no boundary). Algorithm is a
// sequential match with a cached expected value: ONE compare + ONE
// increment + ONE jne on the hot path. No ring, no fingerprint, no
// multiply.
//
// Ten Reports: steady-state, boundary-every-100, cold-start build,
// match-advance, reset, a 1000-op tight loop, the exit of a forward of
// 5000 ops with other keys and with equal keys, and the end of a period of
// 10000 and of 250000 ops. Each scenario gets
// a freshly warmed detector so the bench observes the right phase.

#include <cstddef>
#include <cstdint>

#include <crucible/IterationDetector.h>

#include "bench_harness.h"

using namespace crucible;

namespace {

// Splitmix64 — fast non-cryptographic PRNG for test hashes. Single
// global state is fine; we read from the pre-generated array, and the
// few warmup calls that mutate it leave the bench reproducible as long
// as warmup order is deterministic (it is).
uint64_t splitmix_state = 0xDEADBEEF42ULL;

uint64_t splitmix64() noexcept {
    uint64_t z = (splitmix_state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

// Pre-generated pool of random hashes. Reading from an array (vs
// splitmix64() inline) keeps PRNG cost out of the measurement.
constexpr uint32_t NUM_HASHES = 1u << 16;  // 65536

// The allocation capability of each detector of the bench.
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;
::fixy::FixedArray<SchemaHash, NUM_HASHES> random_hashes{};

// The check of one op on a host with memory for the detector.
[[nodiscard]] CRUCIBLE_INLINE bool check_op(IterationDetector& detector, SchemaHash hash) noexcept {
    return detector.check(kAlloc, hash).expect("the host has memory for the history of the detector");
}

void init_random_hashes() noexcept {
    for (auto const index : random_hashes.indices())
        random_hashes.set(index, SchemaHash{splitmix64()});
}

// Known pattern for signature-match phase tests.
constexpr ::fixy::FixedArray<SchemaHash, IterationDetector::K> SIG{
    SchemaHash{0xAAAABBBBCCCC0001ULL}, SchemaHash{0xAAAABBBBCCCC0002ULL}, SchemaHash{0xAAAABBBBCCCC0003ULL},
    SchemaHash{0xAAAABBBBCCCC0004ULL}, SchemaHash{0xAAAABBBBCCCC0005ULL},
};

// The iteration of the warmup: the K ops of SIG, then 100 ops that the
// warmup fixes once.
constexpr uint32_t WARMUP_LEN = IterationDetector::K + 100;

// The detector accepts a period after it sees an iteration twice, so this
// many turns give a boundary with room to spare.
constexpr uint32_t WARMUP_MAX_TURNS = 8;

// Warm the detector into a confirmed steady state.  The warmup feeds one
// fixed iteration again and again, and it stops at the first boundary, so
// the boundary has just fired.  The detector accepts a period only when the
// ops of one iteration repeat, so random ops between two copies of SIG give
// no boundary.
void warmup_detector(IterationDetector& d) {
    d.reset();
    ::foundation::core::FixedArray<SchemaHash, WARMUP_LEN> iteration{};
    for (::foundation::core::Index<WARMUP_LEN> const index : iteration.indices()) {
        iteration.set(index, index.raw() < IterationDetector::K
                                 ? SIG.at(::fixy::Index<IterationDetector::K>::check(index.raw())
                                              .expect("the test above keeps the index below K"))
                                 : SchemaHash{splitmix64()});
    }
    for (uint32_t turn = 0; turn < WARMUP_MAX_TURNS; turn++) {
        for (SchemaHash const hash : iteration) {
            if (check_op(d, hash)) return;
        }
    }
    ::fixy::fatal("the warmup of the detector gave no boundary in {} turns", WARMUP_MAX_TURNS);
}

// The state of each row lives in a home of the row (bench::RowHome), so the
// distance from the state to the frame of the timed loop depends only on the
// code of the row.  The homes are built in the order of the rows, so the
// state of the generator moves in the same order as before.

// A detector in its steady state: warmup_detector ran on it.
struct WarmDetector {
    IterationDetector detector{};

    WarmDetector() noexcept { warmup_detector(detector); }
};

// A warm detector and a copy of the pool of random hashes, with the position
// of the next hash.
struct SteadyRow {
    WarmDetector warm{};
    ::fixy::FixedArray<SchemaHash, NUM_HASHES> hashes = random_hashes;
    uint32_t hash_idx = 0;
};

// The length of the iteration of the row of the boundaries, and its random
// ops before the K ops of SIG.
constexpr uint32_t ITER_LEN = 100;
constexpr uint32_t kRandomOps = ITER_LEN - IterationDetector::K;

// A warm detector and an iteration of 95 random ops and the K ops of SIG,
// with the position of the next op.  The warmup runs before the random ops
// are drawn.
struct BoundaryRow {
    WarmDetector warm{};
    ::fixy::FixedArray<SchemaHash, ITER_LEN> pattern{};
    ::fixy::Index<ITER_LEN> pat_idx = ::fixy::index<0>();

    BoundaryRow() noexcept {
        for (::fixy::Index<ITER_LEN> const i : pattern.indices()) {
            pattern.set(i, i.raw() < kRandomOps
                               ? SchemaHash{splitmix64()}
                               : SIG.at(::fixy::Index<IterationDetector::K>::check(i.raw() - kRandomOps)
                                            .expect("the last K positions take the ops of SIG")));
        }
    }
};

// A detector that no op reached.
struct FreshRow {
    IterationDetector detector{};
};

// The count of the ops of the forward of the rows of the exits.
constexpr uint32_t FORWARD_LEN = 5000;

// A detector that holds the newest forwards of FORWARD_LEN ops.  Each step
// gives it one op and ends the forward of the newest FORWARD_LEN ops, so each
// forward has its own keys when the ops are random, and the same keys when each
// op is one op.  The detector compares fingerprints, so the place of the
// different op in the forward changes nothing.
struct ForwardRow {
    IterationDetector detector{};
    uint64_t next_op = 0;

    explicit ForwardRow(SchemaHash first) noexcept {
        for (uint32_t op = 0; op < FORWARD_LEN; ++op)
            give(first);
        for (uint32_t forward = 0; forward < 2 * IterationDetector::FORWARDS_HELD; ++forward)
            (void)end_forward(first);
    }

    void give(SchemaHash hash) noexcept {
        (void)check_op(detector, hash);
        ++next_op;
    }

    [[nodiscard]] bool end_forward(SchemaHash hash) noexcept {
        detector.note_mark(IterationDetector::MarkKind::forward_entry, next_op, next_op + 1 - FORWARD_LEN);
        give(hash);
        return detector.end_forward(
            {.length = FORWARD_LEN, .model = IterationDetector::ModelNumber{0}, .is_whole = true, .use = {}});
    }
};

// The largest time of one op while a confirmed period ends, in ns.  The stream leaves the
// period at its middle, and the period ends at its next boundary.  The detector then builds
// its search again from the held ops, so the time grows with the period.  The detect stage
// reads no op in that time.  An op each 0.19 us or faster fills the trace ring while a period
// of 250,000 ops ends.
[[nodiscard]] double break_ns(uint32_t period) noexcept {
    IterationDetector detector{};
    for (uint64_t op = 0; op < 4ULL * period + period / 2; ++op)
        (void)check_op(detector, SchemaHash{op % period + 1});
    if (!detector.confirmed) ::fixy::fatal("the detector confirmed no period of {} ops", period);
    uint64_t largest = 0;
    for (uint64_t other = uint64_t{1} << 40; detector.confirmed; ++other) {
        const uint64_t start = bench::rdtsc_start();
        bench::do_not_optimize(check_op(detector, SchemaHash{other}));
        largest = ::fixy::max(largest, bench::rdtsc_end() - start);
    }
    return static_cast<double>(largest) * bench::Timer::ns_per_cycle();
}

template <std::size_t Runs>
[[nodiscard]] bench::Report report_break(::fixy::TextView name, uint32_t period) {
    ::fixy::HeapArray<double> samples =
        ::fixy::mint_heap_array_with<double>(kAlloc, ::fixy::HeapCount<double>::constant<Runs>(),
                                             [period](std::size_t) noexcept { return break_ns(period); });
    return bench::report_of_samples(bench::name_of(name), ::fixy::ElementCount{1}, samples);
}

// A row of the exits that gives the op at the next position of the pool.
struct OtherForwardRow {
    ForwardRow forwards{SchemaHash{splitmix64()}};
    uint32_t hash_idx = 0;
};

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();

    const bench::JsonTail json = bench::env_json();

    bench::print("=== iteration_detector ===\n");
    bench::print("  sizeof(IterationDetector): {} bytes\n\n", sizeof(IterationDetector));

    init_random_hashes();

    ::fixy::FixedArray<bench::Report, 10> reports{
        // 1. Steady state — no boundary, ~99.5% of real calls. Hot path
        // is one cmp + one inc, everything in the same cache line.
        // The mask keeps the position below NUM_HASHES, so the compiler
        // folds the check of the index.
        bench::run_in_home(
            "check() steady state (no match)", []() noexcept { return SteadyRow{}; },
            [](SteadyRow& row) noexcept {
                bool b = check_op(row.warm.detector,
                                  row.hashes.at(::fixy::Index<NUM_HASHES>::check(row.hash_idx & (NUM_HASHES - 1))
                                                    .expect("a mask of the low bits stays below NUM_HASHES")));
                bench::do_not_optimize(b);
                row.hash_idx++;
            }),

        // 2. Periodic boundaries — 95 random + 5 signature per 100-op
        // cycle. Amortized cost including boundary handling.  The next
        // position is below ITER_LEN on each arm, so the compiler folds the
        // check of the index.
        bench::run_in_home(
            "check() boundaries / 100 ops", []() noexcept { return BoundaryRow{}; },
            [](BoundaryRow& row) noexcept {
                bool b = check_op(row.warm.detector, row.pattern.at(row.pat_idx));
                bench::do_not_optimize(b);
                std::size_t const next = row.pat_idx.raw() + 1;
                row.pat_idx = ::fixy::Index<ITER_LEN>::check(next >= ITER_LEN ? 0 : next)
                                  .expect("the next position wraps to 0 at ITER_LEN");
            }),

        // 3. Signature build from a fresh detector — exercises the
        // cold-start path (signature_len < K, K compares + K stores).
        bench::run_in_home(
            "check() signature build (K=5)", []() noexcept { return FreshRow{}; },
            [](FreshRow& row) noexcept {
                row.detector.reset();
                for (SchemaHash const hash : SIG) {
                    bool b = check_op(row.detector, hash);
                    bench::do_not_optimize(b);
                }
            }),

        // 4. Repeated windows: the K ops of an earlier window, then 10
        // random ops.  The window that ends at the last of the K ops has
        // earlier copies, so the search tests candidates on that op.
        bench::run_in_home(
            "check() match advance (K=5 + 10 rand)", []() noexcept { return WarmDetector{}; },
            [](WarmDetector& row) noexcept {
                for (SchemaHash const hash : SIG) {
                    bool b = check_op(row.detector, hash);
                    bench::do_not_optimize(b);
                }
                for (uint32_t i = 0; i < 10; i++) {
                    (void)check_op(row.detector, SchemaHash{splitmix64()});
                }
            }),

        // 5. reset() — rare (only when current_trace is recycled), but
        // worth a known upper bound. do_not_optimize on signature_len
        // implies a "memory" clobber, so no additional fence needed.
        bench::run_in_home(
            "reset()", []() noexcept { return WarmDetector{}; },
            [](WarmDetector& row) noexcept {
                row.detector.reset();
                bench::do_not_optimize(row.detector.signature_len.get());
            }),

        // 6. Sustained 1000-op batch — simulates one bg-drain cycle
        // through a full kernel epoch. p50 divided by 1000 = effective
        // per-op cost at scale.
        bench::run_in_home(
            "check() × 1000 (sustained)", []() noexcept { return SteadyRow{}; },
            [](SteadyRow& row) noexcept {
                constexpr uint32_t BATCH = 1000;
                for (uint32_t i = 0; i < BATCH; i++) {
                    bool b = check_op(row.warm.detector,
                                      row.hashes.at(::fixy::Index<NUM_HASHES>::check(row.hash_idx & (NUM_HASHES - 1))
                                                        .expect("a mask of the low bits stays below NUM_HASHES")));
                    bench::do_not_optimize(b);
                    row.hash_idx++;
                }
            }),

        // 7. One op and the exit of a forward of 5000 ops that equals none of
        // the held forwards: a fingerprint for each held one.
        bench::run_in_home(
            "end_forward() 5000 ops, other keys", []() noexcept { return OtherForwardRow{}; },
            [](OtherForwardRow& row) noexcept {
                bool b = row.forwards.end_forward(
                    random_hashes.at(::fixy::Index<NUM_HASHES>::check(row.hash_idx & (NUM_HASHES - 1))
                                         .expect("a mask of the low bits stays below NUM_HASHES")));
                bench::do_not_optimize(b);
                row.hash_idx++;
            }),

        // 8. One op and the exit of a forward of 5000 ops that equals the last
        // one: the compare reads each key of the two.
        bench::run_in_home(
            "end_forward() 5000 ops, equal keys", []() noexcept { return ForwardRow{SIG.at(::fixy::index<0>())}; },
            [](ForwardRow& row) noexcept {
                bool b = row.end_forward(SIG.at(::fixy::index<0>()));
                bench::do_not_optimize(b);
            }),

        // 9 and 10. The end of a confirmed period (break_ns).
        report_break<21>("end of a period of 10000 ops", 10000),
        report_break<9>("end of a period of 250000 ops", 250000),
    };

    bench::emit_reports(reports.view(), json);
    return 0;
}
