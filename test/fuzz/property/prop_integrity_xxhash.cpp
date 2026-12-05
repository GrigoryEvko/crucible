// ═══════════════════════════════════════════════════════════════════
// prop_integrity_xxhash.cpp — streaming-vs-one-shot path-equivalence
// fuzzer for the cntp XXH64 checksum (cntp/Integrity.h).
//
// Integrity.h ships TWO implementations of the same mathematical
// function: the straight-line one-shot `xxhash64_raw(span, seed)` and
// the buffered streaming `XxHash64State::update()/digest()`.  They
// share the core round primitives (process_stripe / merge_round64 /
// finalize_tail), but the streaming path adds a fiddly buffer-carry
// state machine — accumulate sub-stripe bytes into `memory_`, complete
// a partial stripe via `fill = 32 - memory_size_`, then carry the
// trailing `len mod 32` bytes forward for the next update or for the
// final `digest()` tail.  That carry logic is the classic divergence
// site for hand-rolled streaming hashes, and it was NEARLY untested:
// the one existing streaming assertion in test_cntp_integrity.cpp feeds
// a 96-byte (= 3·32, exact-multiple) payload in a single fixed 7/25/64
// chunking, which leaves `memory_size_ == 0` at digest() and therefore
// never exercises digest()'s `finalize_tail(hash, memory_, memory_size_)`
// with a non-empty tail, nor a sub-stripe (<32) streamed input, nor any
// byte-at-a-time carry.  A regression that mishandled the trailing
// partial bytes would slip past that single test — and corrupt content-
// addressing / Cipher integrity (DetSafe-critical: same bytes MUST hash
// identically whether checksummed in one shot or incrementally).
//
// The reference here is the one-shot path (a DIFFERENT code path: no
// buffer, no carry, a single `do/while` stripe loop).  This is a path-
// equivalence differential targeting the streaming buffer-carry state
// machine — not an independent reimplementation of XXH64.  For each
// random payload we stream it THREE ways and require every digest to
// match the one-shot raw hash bit-for-bit:
//   * Whole     — one update() of the entire payload (update-once ==
//                 one-shot baseline);
//   * ByteWise  — update() one byte at a time (maximal carry stress —
//                 every byte transits the accumulate path and the final
//                 `len mod 32` bytes land in memory_ for digest's tail);
//   * Random    — split into uniform-random chunk sizes drawn from a
//                 Draw of the spec seed (broad boundary coverage).
//
// ZeroHash admission is tied across paths too: if the one-shot raw hash
// is 0, digest() must return unexpected(ZeroHash); otherwise digest()
// must succeed with value() == the raw hash.  Both paths feed the same
// `admit_integrity_hash`, so this also witnesses admission consistency.
//
// Four length modes — Small (<32, sub-stripe + tail-only), Boundary
// (exact multiples of 32, empty tail), TailHeavy (32·k + r, r∈[1,31] —
// the carried-tail corner), Random ([0, kMaxLen]) — so the boundary the
// existing test missed is exercised densely, not just sampled.  The
// hash seed is 0 half the time (exercises both XxHash64State ctor
// branches: seed==0 vs seed!=0 v1..v4 derivation).
// ═══════════════════════════════════════════════════════════════════

#include "property_main.h"
#include "random_input.h"

#include <crucible/cntp/Integrity.h>
#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace ci = crucible::cntp;
using crucible::fuzz::prop::Draw;

inline constexpr std::uint32_t kMaxLen = 256;  // ≥ 8 full stripes + tail

enum class LenMode : std::uint8_t {
    Small = 0,  // [0, 31]      — sub-stripe; seed+prime5 + tail-only
    Boundary = 1,  // {0,32,...,256} — exact stripe multiples, empty tail
    TailHeavy = 2,  // 32·k + r, r∈[1,31] — carried-tail corner
    Random = 3,  // [0, kMaxLen]
};

struct Spec {
    ::foundation::core::FixedArray<std::byte, kMaxLen> bytes{};
    std::uint32_t len = 0;
    std::uint64_t hash_seed = 0;  // 0 half the time, else random
    std::uint64_t chunk_seed = 0;  // drives the Random-chunking split
    LenMode mode = LenMode::Random;
    ::fixy::FixedArray<std::uint8_t, 7> pad{};
};

[[nodiscard]] std::uint32_t gen_len(Draw& draw, LenMode mode) noexcept {
    switch (mode) {
        case LenMode::Small:
            return draw.integer<std::uint32_t>(0, 31);
        case LenMode::Boundary:
            return 32u * draw.integer<std::uint32_t>(0, kMaxLen / 32u);  // {0,32,...,256}
        case LenMode::TailHeavy: {
            const std::uint32_t full = draw.integer<std::uint32_t>(0, 7);  // [0, 7] stripes
            const std::uint32_t tail = draw.integer<std::uint32_t>(1, 31);
            return 32u * full + tail;
        }
        case LenMode::Random:
            return draw.integer<std::uint32_t>(0, kMaxLen);
        default:
            ::fixy::unreachable();
    }
}

// The populated prefix of the bytes of a spec.
[[nodiscard]] ::fixy::View<std::byte const> prefix_of(const Spec& spec CRUCIBLE_LIFETIMEBOUND) noexcept {
    return spec.bytes.view().window(0, spec.len).expect("the length is at most kMaxLen");
}
void prefix_of(const Spec&&) = delete("the View borrows the spec, and a temporary ends with the full expression");

// One-shot raw hash over the populated prefix.
[[nodiscard]] std::uint64_t one_shot_raw(const Spec& spec) noexcept {
    return ci::xxhash64_raw(prefix_of(spec), spec.hash_seed);
}

// Stream `spec` through a fresh state with the given chunk plan, then
// digest.  Returns true iff the digest is consistent with `expected_raw`
// (value-equal when nonzero, ZeroHash error when zero).
template <typename ChunkFn>
[[nodiscard]] bool streamed_matches(const Spec& spec, std::uint64_t expected_raw, ChunkFn&& feed) noexcept {
    auto state = ci::xxhash64_streaming(spec.hash_seed);
    if (!feed(state)) return false;  // an update() reported an error

    auto digested = state.digest();
    if (expected_raw == 0) {
        // Both paths feed admit_integrity_hash → both must reject 0.
        return digested.is_err()
            && digested.err().expect("the digest holds its refusal") == ci::IntegrityError::ZeroHash;
    }
    return digested.is_ok() && std::move(digested).expect("the digest is admitted").value() == expected_raw;
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    using namespace crucible::fuzz::prop;

    holds_on_each(
        test, plan, "integrity_xxhash", RunCount{1000},
        // ── Generator ──
        [](Draw& draw) noexcept -> Spec {
            Spec spec{};
            spec.mode = draw.enumerator<LenMode>();
            spec.len = gen_len(draw, spec.mode);
            for (auto index : spec.bytes.indices()) {
                if (index.raw() >= spec.len) break;
                spec.bytes.set(index, std::byte{draw.integer<std::uint8_t>(0, 0xFF)});
            }
            spec.hash_seed = draw.boolean() ? draw.word() : 0u;
            spec.chunk_seed = draw.word();
            return spec;
        },
        // ── Property ──
        [](const Spec& spec) noexcept -> bool {
            const auto bytes = prefix_of(spec);
            const std::uint64_t expected_raw = one_shot_raw(spec);

            // Strategy 1 — Whole: a single update of the entire payload.
            const bool whole_ok = streamed_matches(
                spec, expected_raw, [&](ci::XxHash64State& st) noexcept -> bool { return st.update(bytes).is_ok(); });
            if (!whole_ok) return false;

            // Strategy 2 — ByteWise: one byte per update.  Maximal carry
            // stress; the trailing len mod 32 bytes land in memory_ for
            // digest()'s finalize_tail — the path the single fixed test
            // never reaches.
            const bool bytewise_ok = streamed_matches(spec, expected_raw, [&](ci::XxHash64State& st) noexcept -> bool {
                for (std::uint32_t i = 0; i < spec.len; ++i) {
                    if (!st.update(bytes.window(i, 1).expect("the byte is part of the prefix")).is_ok()) {
                        return false;
                    }
                }
                return true;
            });
            if (!bytewise_ok) return false;

            // Strategy 3 — Random: uniform-random chunk sizes from a
            // Draw of the spec seed (deterministic + reproducible).
            const bool random_ok = streamed_matches(spec, expected_raw, [&](ci::XxHash64State& st) noexcept -> bool {
                Draw chunk_draw{spec.chunk_seed, 0};
                std::uint32_t offset = 0;
                // Bounded draws guarantee termination even under an
                // (astronomically unlikely) run of zero-size chunks;
                // a zero take is legal and exercises update()'s
                // empty-span early return, so we permit it but flush
                // the remainder once the draw budget is spent.
                std::uint32_t draws = 0;
                constexpr std::uint32_t kMaxDraws = 4u * kMaxLen;
                while (offset < spec.len && draws < kMaxDraws) {
                    const std::uint32_t remaining = spec.len - offset;
                    const std::uint32_t take = chunk_draw.integer<std::uint32_t>(0, remaining);
                    if (!st.update(bytes.window(offset, take).expect("the chunk is part of the prefix")).is_ok()) {
                        return false;
                    }
                    offset += take;
                    ++draws;
                }
                if (offset < spec.len
                    && !st.update(bytes.window(offset, spec.len - offset).expect("the rest is part of the prefix"))
                            .is_ok()) {
                    return false;
                }
                return true;
            });
            return random_ok;
        });
    return 0;
}
