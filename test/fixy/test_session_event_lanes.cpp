// The shared lanes of a session event (fixy/session/EventLog.h).  Each kind
// of event reads the schema lane, the hash lane, the branch byte, the control
// byte, the crash byte and the two thresholds in its own way.  An accessor
// reads its lane only for a kind that has its reading.  A read for another
// kind ends the process, so each case below runs in a child process.  The
// read for the right kind gives the value that the factory wrote, and the
// bytes of each event stay the bytes of the stored format.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/session/EventLog.h>

#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace {

namespace s = ::fixy::session;

using ::fixy::check::expect_dies;
using ::fixy::check::pass;

constexpr s::RoleTagId kSelf{std::uint64_t{1}};
constexpr s::RoleTagId kPeer{std::uint64_t{2}};

// The prefix of the report of a failed precondition.
constexpr ::fixy::TextView kViolation{"foundation: contract violation: "};

[[nodiscard]] constexpr s::SessionEvent stop_event() noexcept {
    return s::SessionEvent::stop(kSelf, kPeer, kPeer, s::StopReasonKind::PeerCrashed, s::CrashCause::Throw,
                                 s::RecoveryPathHash{9});
}

[[nodiscard]] constexpr s::SessionEvent cipher_event() noexcept {
    return s::SessionEvent::cipher_event(s::SessionOp::TierPromote, s::StepId{4}, s::StateHash{8},
                                         s::CipherEventOrder{std::uint64_t{7}}, s::SourceTierOf{s::CipherTierTag::Warm},
                                         s::TargetTierOf{s::CipherTierTag::Hot});
}

// The read of each lane for a kind that has its reading gives the value of
// the factory.
static_assert(stop_event().stopped_role() == kPeer);
static_assert(stop_event().recovery_path() == s::RecoveryPathHash{9});
static_assert(stop_event().crash_cause() == s::CrashCause::Throw);
static_assert(cipher_event().cipher_from_tier() == s::CipherTierTag::Warm);
static_assert(cipher_event().cipher_content() == s::StateHash{8});
static_assert(s::SessionEvent::select(kSelf, kPeer, s::BranchIndex{3}).branch_index() == s::BranchIndex{3});
static_assert(s::SessionEvent::delegate_handoff(kSelf, kPeer, s::StateHash{5}, s::InnerPermSetHash{6}).inner_perm_set()
              == s::InnerPermSetHash{6});

// The schema lane of a stop holds the stopped role, and no schema hash.
void schema_lane_refuses_another_kind(::fixy::TestRunnerCtx const& test) {
    expect_dies(test, [] noexcept { static_cast<void>(stop_event().payload_schema()); }, kViolation);
    pass(test, "  schema_lane_refuses_another_kind: PASSED\n");
}

// The hash lane of a stop holds the recovery path, and no payload hash.
void hash_lane_refuses_another_kind(::fixy::TestRunnerCtx const& test) {
    expect_dies(test, [] noexcept { static_cast<void>(stop_event().payload_hash()); }, kViolation);
    pass(test, "  hash_lane_refuses_another_kind: PASSED\n");
}

// The branch byte of a persistence event holds the source tier, and no
// branch.
void branch_lane_refuses_another_kind(::fixy::TestRunnerCtx const& test) {
    expect_dies(test, [] noexcept { static_cast<void>(cipher_event().branch_index()); }, kViolation);
    pass(test, "  branch_lane_refuses_another_kind: PASSED\n");
}

// The control byte of a detach holds the reason of the detach, and no fate of
// a delivery.
void control_byte_refuses_another_kind(::fixy::TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            static_cast<void>(
                s::SessionEvent::detach(kSelf, kPeer, s::DetachReasonKind::AsyncCancellation).delivery_fate());
        },
        kViolation);
    pass(test, "  control_byte_refuses_another_kind: PASSED\n");
}

// The crash byte belongs to a stop only.
void crash_byte_refuses_another_kind(::fixy::TestRunnerCtx const& test) {
    expect_dies(
        test, [] noexcept { static_cast<void>(s::SessionEvent::send(kSelf, kPeer, s::SchemaHash{4}).crash_cause()); },
        kViolation);
    pass(test, "  crash_byte_refuses_another_kind: PASSED\n");
}

// The thresholds belong to an epoched hand-off only.
void thresholds_refuse_another_kind(::fixy::TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            static_cast<void>(
                s::SessionEvent::delegate_handoff(kSelf, kPeer, s::StateHash{5}, s::InnerPermSetHash{6}).min_epoch());
        },
        kViolation);
    pass(test, "  thresholds_refuse_another_kind: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    schema_lane_refuses_another_kind(test);
    hash_lane_refuses_another_kind(test);
    branch_lane_refuses_another_kind(test);
    control_byte_refuses_another_kind(test);
    crash_byte_refuses_another_kind(test);
    thresholds_refuse_another_kind(test);
    return 0;
}
