// ═══════════════════════════════════════════════════════════════════
// prop_iteration_detector.cpp — black-box correctness fuzzer for
// IterationDetector (L6 Graphs).
//
// IterationDetector watches the background thread's stream of op
// schema-hashes and reports an iteration boundary once a K=5 signature
// matches twice (two-match warmup confirmation).  That boolean gates
// COMPILED-mode activation: a false positive compiles a non-repeating
// trace (→ guaranteed divergence on the next op); a false negative
// leaves the model stuck in RECORD mode forever.  It had only
// scenario-based unit coverage, no randomized fuzzer.
//
// The detection heuristic is bespoke, so re-implementing it as an
// oracle would be a tautology, not a test.  Instead this fuzzer asserts
// black-box properties that need zero knowledge of the K-signature
// internals:
//
//   (P1) No false positive: an all-distinct (never-repeating) stream
//        must never report a boundary — no K-window can recur, so no
//        match can complete twice.
//   (P2) Determinism (DetSafe): two detectors fed the same stream emit
//        identical boolean sequences.
//   (P3) True positive: a clean period-P (P>=K, distinct-within-period)
//        stream repeated >=4 times must report at least one boundary —
//        otherwise COMPILED mode could never engage.
//   (P4) Reset fidelity: after reset(), re-feeding the same stream
//        reproduces the from-fresh sequence (behavioral witness of the
//        six reset() POST invariants).
//   (universal) Signature-build phase (first K ops) never reports a
//        boundary — a detector cannot fire before its own signature
//        exists.
//
// P1 and P3 are opposite-direction, so a vacuous check cannot satisfy
// both: the fuzzer passing on both the distinct and periodic modes is
// itself the proof that the detector genuinely distinguishes repeating
// from non-repeating input.
// ═══════════════════════════════════════════════════════════════════

#include "property_main.h"
#include "random_input.h"

#include <crucible/IterationDetector.h>
#include <crucible/Types.h>
#include <fixy/Core.h>

#include <cstdint>

namespace {

inline constexpr uint32_t kK = crucible::IterationDetector::K;  // 5
inline constexpr uint32_t kMaxLen = 512;

enum class Mode : uint8_t {
    Distinct = 0,
    Periodic = 1,
    Random = 2
};

template <class T>
using Stream = ::fixy::FixedArray<T, kMaxLen>;

// The element at position of a stream.  Each position that the test reads
// is below the length of the stream, which is at most kMaxLen.
template <class T>
[[nodiscard]] T const& at_position(Stream<T> const& stream CRUCIBLE_LIFETIMEBOUND, uint32_t position) noexcept {
    return stream.at(::fixy::Index<kMaxLen>::check(position).expect("a position of a stream is below kMaxLen"));
}
template <class Whole, class... Rest>
void at_position(Whole const&&, Rest&&...) =
    delete("the reference names an element of the stream, and a temporary ends with the full expression");

// Writes value at position of a stream.  Each position that the test writes
// is below the length of the stream, which is at most kMaxLen.
template <class T>
void write_at_position(Stream<T>& stream, uint32_t position, T const value) noexcept {
    stream.set(::fixy::Index<kMaxLen>::check(position).expect("a position of a stream is below kMaxLen"), value);
}

struct StreamSpec {
    Stream<uint64_t> hashes{};
    uint32_t len = 0;
    Mode mode = Mode::Random;
    ::fixy::FixedArray<uint8_t, 3> pad{};
};

// Feed the whole stream through one detector, recording per-op results.
void feed(const StreamSpec& spec, Stream<bool>& out) noexcept {
    crucible::IterationDetector det{};
    for (uint32_t i = 0; i < spec.len; ++i) {
        write_at_position(
            out, i,
            det.check(::foundation::effects::testing::test().alloc, crucible::SchemaHash{at_position(spec.hashes, i)}));
    }
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    using namespace crucible::fuzz::prop;

    holds_on_each(
        test, plan, "iteration_detector", RunCount{1000},
        // ── Generator: one of three stream shapes ──
        [](Draw& draw) noexcept -> StreamSpec {
            StreamSpec spec{};
            spec.mode = draw.enumerator<Mode>();
            switch (spec.mode) {
                case Mode::Distinct: {
                    // Strictly increasing, all-distinct, non-zero — no
                    // K-window ever recurs.
                    spec.len = draw.integer<std::uint32_t>(kK, kMaxLen - 1);
                    const uint64_t base = draw.integer<std::uint64_t>(1, 1000);
                    for (uint32_t i = 0; i < spec.len; ++i)
                        write_at_position(spec.hashes, i, base + i);
                    break;
                }
                case Mode::Periodic: {
                    // Period P in [K, K+8], distinct within a period so the
                    // signature (first K) recurs only at period starts.
                    const uint32_t period = draw.integer<std::uint32_t>(kK, kK + 8);
                    const uint32_t reps = draw.integer<std::uint32_t>(4, 7);
                    const uint64_t base = draw.integer<std::uint64_t>(1, 1000);
                    spec.len = period * reps;  // <= 13*7=91
                    for (uint32_t i = 0; i < spec.len; ++i)
                        write_at_position(spec.hashes, i, base + (i % period));
                    break;
                }
                case Mode::Random: {
                    spec.len = draw.integer<std::uint32_t>(0, kMaxLen);
                    for (uint32_t i = 0; i < spec.len; ++i)
                        write_at_position(spec.hashes, i, draw.word());
                    break;
                }
                default:
                    ::fixy::unreachable();  // the draw gives an enumerator of Mode
            }
            return spec;
        },
        // ── Property: feed + check (P1)-(P4) + universal ──
        [](const StreamSpec& spec) noexcept -> bool {
            Stream<bool> r1{};
            feed(spec, r1);

            // Universal: signature-build phase (first min(K,len) ops) never fires.
            const uint32_t build_n = spec.len < kK ? spec.len : kK;
            for (uint32_t i = 0; i < build_n; ++i)
                if (at_position(r1, i)) return false;

            // (P2) Determinism: a second fresh detector matches.
            Stream<bool> r2{};
            feed(spec, r2);
            for (uint32_t i = 0; i < spec.len; ++i)
                if (at_position(r1, i) != at_position(r2, i)) return false;

            // (P4) Reset fidelity: reset mid-stream-fed detector, re-feed,
            //      must reproduce the from-fresh sequence.
            {
                crucible::IterationDetector det{};
                // Dirty the detector with a prefix, then reset.
                for (uint32_t i = 0; i < spec.len; ++i)
                    (void)det.check(::foundation::effects::testing::test().alloc,
                                    crucible::SchemaHash{at_position(spec.hashes, i)});
                det.reset();
                for (uint32_t i = 0; i < spec.len; ++i) {
                    const bool got = det.check(::foundation::effects::testing::test().alloc,
                                               crucible::SchemaHash{at_position(spec.hashes, i)});
                    if (got != at_position(r1, i)) return false;
                }
            }

            // Mode-specific.
            if (spec.mode == Mode::Distinct) {
                // (P1) No false positive on a never-repeating stream.
                for (uint32_t i = 0; i < spec.len; ++i)
                    if (at_position(r1, i)) return false;
            } else if (spec.mode == Mode::Periodic) {
                // (P3) A clean repeating period must fire at least once.
                bool any = false;
                for (uint32_t i = 0; i < spec.len; ++i)
                    any = any || at_position(r1, i);
                if (!any) return false;
            }
            return true;
        });
    return 0;
}
