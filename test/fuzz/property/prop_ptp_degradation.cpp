// ═══════════════════════════════════════════════════════════════════
// prop_ptp_degradation.cpp — priority + signed-abs fuzzer for the PTP
// daemon-report degradation classifier (topology/Ptp.h
// ptp_degradation_reason).
//
// ptp_degradation_reason maps a ptp4l/phc2sys daemon report to the FIRST
// failing reason in a fixed priority order: daemon-down (ptp4l, then
// phc2sys), grandmaster-missing, servo-unlocked, excessive-offset, then
// excessive-skew.  Two parts are bug-prone: (1) the offset gate computes
// |offset_from_master_ns| with the unsigned-wrap idiom
// `offset<0 ? 0u - (uint64)offset : (uint64)offset` — correct only
// because it never negates a signed INT64_MIN (which is UB); (2) the
// priority order decides which reason wins when several conditions hold
// at once (a reordered check would mis-classify, e.g. report
// ExcessiveSkew while the grandmaster is actually missing → operator
// chases the wrong fault).  This is the only property test for the
// topology PTP surface; test_ptp pins hand-picked cases.
//
// The INDEPENDENT oracle re-derives the result two ways that share
// nothing with production: the absolute offset via a SIGNED 128-bit
// negate (`o < 0 ? -o : o`, where o is __int128 so INT64_MIN negates
// safely) compared to the threshold, and the priority as an explicit
// if-chain mirroring the documented order — so any reordering or any
// abs/comparison defect (e.g. >= vs >, or a wrong INT64_MIN abs) surfaces
// as a mismatch.  Reports are generated with all fields independent so
// MULTIPLE degradation conditions frequently hold together, exercising
// the first-wins priority; offsets are corner-biased to {INT64_MIN,
// INT64_MAX, 0, ±1, small} and the accepted bounds to small / near-max
// so the |offset| > max_offset and skew > max_skew boundaries fire
// densely against small thresholds.
// ═══════════════════════════════════════════════════════════════════

#include "property_main.h"
#include "random_input.h"

#include <crucible/topology/Ptp.h>

#include <cstdint>

namespace {

namespace ct = crucible::topology;
using crucible::fuzz::prop::Draw;

inline constexpr std::uint64_t kU64Max = ::fixy::max_of<std::uint64_t>;

// 128-bit accumulators for the independent absolute-offset oracle.
// __extension__ silences -Wpedantic (matches test/fuzz/property/prop_checked_arith.cpp).
__extension__ using w_s = __int128;
__extension__ using w_u = unsigned __int128;

struct Spec {
    std::uint8_t ptp4l = 0;
    std::uint8_t phc2sys = 0;
    std::uint8_t grandmaster = 0;
    std::uint8_t servo = 0;  // 0..6 → PtpServoState
    std::int64_t offset = 0;
    std::uint64_t skew_bound = 1;  // ≥ 1 (Positive contract)
    std::uint64_t max_skew = 1;
    std::uint64_t max_offset = 1;
};

[[nodiscard]] std::int64_t gen_offset(Draw& draw) noexcept {
    switch (draw.integer<std::uint32_t>(0, 6)) {
        case 0:
            return ::fixy::min_of<std::int64_t>;  // INT64_MIN abs edge
        case 1:
            return ::fixy::max_of<std::int64_t>;
        case 2:
            return 0;
        case 3:
            return -1;
        case 4:
            return 1;
        case 5:
            return draw.integer<std::int64_t>(-2000, 1999);
        default:
            return draw.integer<std::int64_t>(::fixy::min_of<std::int64_t>, ::fixy::max_of<std::int64_t>);
    }
}

// Positive bound (≥ 1); biased small so the offset/skew boundaries fire.
[[nodiscard]] std::uint64_t gen_bound(Draw& draw) noexcept {
    switch (draw.integer<std::uint32_t>(0, 4)) {
        case 0:
            return 1u;
        case 1:
            return draw.integer<std::uint64_t>(1, 2000);
        case 2:
            return kU64Max;
        case 3:
            return kU64Max - draw.integer<std::uint64_t>(0, 3);
        default:
            return draw.word() | 1u;  // nonzero
    }
}

[[nodiscard]] ct::PtpServoState servo_of(std::uint8_t raw) noexcept {
    return ::fixy::enum_at<ct::PtpServoState>(raw % 7u).expect("an index below 7 names one of the 7 servo states");
}

// Independent re-derivation of the priority classifier.
[[nodiscard]] ct::PtpDegradationReason oracle(const Spec& s) noexcept {
    using R = ct::PtpDegradationReason;
    if (s.ptp4l == 0u) return R::Ptp4lUnavailable;
    if (s.phc2sys == 0u) return R::Phc2sysUnavailable;
    if (s.grandmaster == 0u) return R::GrandmasterMissing;
    const ct::PtpServoState servo = servo_of(s.servo);
    if (servo != ct::PtpServoState::Slave && servo != ct::PtpServoState::Master) {
        return R::ServoUnlocked;
    }
    // |offset| via signed 128-bit negate — INT64_MIN negates safely.
    const w_s o = static_cast<w_s>(s.offset);
    const w_u abs_offset = o < 0 ? static_cast<w_u>(-o) : static_cast<w_u>(o);
    if (abs_offset > static_cast<w_u>(s.max_offset)) return R::ExcessiveOffset;
    if (s.skew_bound > s.max_skew) return R::ExcessiveSkew;
    return R::None;
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    using namespace crucible::fuzz::prop;

    holds_on_each(
        test, plan, "ptp_degradation", RunCount{1000},
        [](Draw& draw) noexcept -> Spec {
            // A field of a daemon state is 0 in about one draw of four.
            return Spec{
                .ptp4l = static_cast<std::uint8_t>(draw.integer<std::uint8_t>(0, 3) == 0 ? 0u : 1u),
                .phc2sys = static_cast<std::uint8_t>(draw.integer<std::uint8_t>(0, 3) == 0 ? 0u : 1u),
                .grandmaster = static_cast<std::uint8_t>(draw.integer<std::uint8_t>(0, 3) == 0 ? 0u : 1u),
                .servo = draw.integer<std::uint8_t>(0, 6),
                .offset = gen_offset(draw),
                .skew_bound = gen_bound(draw),
                .max_skew = gen_bound(draw),
                .max_offset = gen_bound(draw),
            };
        },
        [](const Spec& s) noexcept -> bool {
            const ct::PtpDaemonReport report{
                .ptp4l_running = s.ptp4l != 0u,
                .phc2sys_running = s.phc2sys != 0u,
                .grandmaster_present = s.grandmaster != 0u,
                .servo = servo_of(s.servo),
                .offset_from_master_ns = s.offset,
                .mean_path_delay_ns = ::fixy::mint_refined<::fixy::positive>(std::uint64_t{1}),
                .frequency_adjustment_ppb = 0,
                .skew_bound_ns = ::fixy::mint_refined<::fixy::positive>(s.skew_bound),
                .max_accepted_skew_ns = ::fixy::mint_refined<::fixy::positive>(s.max_skew),
                .max_accepted_offset_ns = ::fixy::mint_refined<::fixy::positive>(s.max_offset),
                .sequence = 0,
            };
            return ct::ptp_degradation_reason(report) == oracle(s);
        });
    return 0;
}
