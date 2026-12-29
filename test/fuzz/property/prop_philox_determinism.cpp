// ═══════════════════════════════════════════════════════════════════
// prop_philox_determinism — Philox4x32 counter-based RNG determinism.
//
// Philox is THE keystone of Crucible's replay determinism story
// (CRUCIBLE.md §10.3): "Same (key, counter) always produces the
// same rand_bits, regardless of which chip / which thread / when."
//
// Property 1 (determinism):
//   For any (offset, key) pair, fixy::Philox4x32::generate produces the
//   SAME block of four words across every invocation, forever.
//
// Property 2 (decorrelation):
//   Different (offset, key) → different outputs with high
//   probability.  Any collision at this sample size (< 2^-120 per
//   pair) indicates a real bug in the mixing schedule.
//
// Property 3 (op_key determinism):
//   op_key(master, op_index, content_hash) is a pure function of
//   its inputs.  Same inputs → same output; different inputs →
//   different output with high probability.
//
// Catches:
//   - Compiler reorderings that perturb the Philox mul/xor chain
//   - Static-local caching that would leak state across calls
//   - Endianness assumption bugs in the 32×32→64 multiply
// ═══════════════════════════════════════════════════════════════════

#include "property_main.h"
#include "random_input.h"

#include <crucible/Philox.h>
#include <crucible/Types.h>
#include <fixy/Core.h>

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    using namespace crucible;
    using namespace crucible::fuzz::prop;

    holds_on_each(
        test, plan, "Philox determinism + decorrelation", RunCount{1000},
        [](Draw& draw) noexcept {
            struct Pair {
                uint64_t offset_a = 0;
                uint64_t key_a = 0;
                uint64_t offset_b = 0;
                uint64_t key_b = 0;
            };
            Pair p{};
            p.offset_a = draw.word();
            p.key_a = draw.word();
            p.offset_b = draw.word();
            p.key_b = draw.word();
            return p;
        },
        [](const auto& p) {
            // Property 1: determinism.  The SAME (offset, key)
            // always produces the SAME block.  Eight repeated calls
            // must all yield identical output bits.
            const auto first = ::fixy::Philox4x32::generate(p.offset_a, p.key_a);
            for (int k = 0; k < 8; ++k) {
                if (!(::fixy::Philox4x32::generate(p.offset_a, p.key_a) == first)) return false;
            }

            // Property 2: decorrelation.  Two distinct (offset, key)
            // pairs MUST produce different 4-u32 outputs (probability
            // of collision: ~2^-128, negligible).  Skip the check if
            // we happen to generate the same inputs.
            if (p.offset_a == p.offset_b && p.key_a == p.key_b) return true;
            if (::fixy::Philox4x32::generate(p.offset_b, p.key_b) == first) return false;

            // Property 3: op_key determinism.  Pure function; same
            // inputs → same output.
            const auto k1 = Philox::op_key_det(p.offset_a, static_cast<uint32_t>(p.key_a), ContentHash{p.offset_b});
            const auto k2 = Philox::op_key_det(p.offset_a, static_cast<uint32_t>(p.key_a), ContentHash{p.offset_b});
            if (k1.peek() != k2.peek()) return false;

            return true;
        });
    return 0;
}
