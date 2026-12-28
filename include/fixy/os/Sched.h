#pragma once

// Setting a real-time policy, a deadline budget, or a lower nice value needs
// CAP_SYS_NICE and fails for an unprivileged thread. A proof that claims the
// thread is pinned, real-time or niced must not exist when the syscall failed,
// so every mint here returns the error of the kernel in a Result and lets the
// caller decide.
//
// Scheduling frames
//   A scheduling proof cannot copy and cannot move, because the policy or
//   the nice value belongs to the thread that set it.  So
//   mint_scheduler_policy and mint_priority build the proof in their own
//   frame after the system call, and they lend it to a body as a Ref with
//   the brand of the frame.  The proof exists only inside the frame.  The
//   mint gives the result of the body, or Unit for a body that gives
//   nothing.  That result leaves the frame, so it holds no borrow and names
//   no brand of the frame (FrameResult of foundation/core/Choice.h).  The
//   kernel keeps the policy or the nice value after the frame ends: the end
//   of the proof changes no setting of the thread.

#include <fixy/Ctx.h>
#include <fixy/os/CpuPinned.h>
#include <fixy/os/SchedClass.h>
#include <fixy/os/ThreadName.h>
#include <foundation/Brand.h>
#include <foundation/Lifetime.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/Graded.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Id.h>
#include <foundation/core/Ref.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/diag/RowHash.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>
#include <foundation/os/SchedWords.h>
#include <foundation/os/Vdso.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::sched {

// sf names ::fixy, where the pin proof and the scheduling-class proof
// live.
namespace sf = ::fixy;
namespace eff = ::foundation::effects;
namespace ml = ::foundation::algebra::lattices;
namespace sc = ::fixy::atom::syscall;

using sf::PinningPosture;
using sf::SchedulerPolicy_v;
using ml::AffinityMask;

// The payload of a scheduling proof carries nothing. The authority is the
// type, so a unit value is enough.
using ProofUnit = int;

// The nice value is a flat integer over [-20, 19] rather than a lattice, so
// no graded wrapper fits and this surface owns the witness.
//
// The witness is a proof that setpriority succeeded for the calling
// thread.  So it has the shape of the scheduling-class proof in
// fixy/os/SchedClass.h.  Its one constructor takes the key of
// SchedProofDoor, and only the door builds that key, after the syscall of
// mint_priority returned.  The witness is neither copyable nor movable,
// because the nice value belongs to the thread that set it, and a copy or
// a move could carry the claim to another thread.
template <int Nice>
    requires(Nice >= -20 && Nice <= 19)
class [[nodiscard]] SchedPriority final {
public:
    static constexpr int nice = Nice;
    using row_discipline = SchedPriority;
    using row_payload = ::foundation::diag::row_payloads<>;

    // User-provided, so the type is not an aggregate and not an
    // implicit-lifetime type.
    explicit constexpr SchedPriority(::foundation::algebra::grade_key<SchedProofDoor> const&) noexcept {}

    SchedPriority(const SchedPriority&) = delete("a nice value belongs to the thread that set it, and a copy could "
                                                 "reach another thread");
    SchedPriority(SchedPriority&&) = delete("a nice value belongs to the thread that set it, and a move could carry "
                                            "the claim to another thread");
    SchedPriority& operator=(const SchedPriority&) = delete("a priority proof is not assignable");
    SchedPriority& operator=(SchedPriority&&) = delete("a priority proof is not assignable");
    ~SchedPriority() = default;

private:
    // No byte route builds a proof, so no proof claims a nice value that no
    // syscall set.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

namespace detail {

// The policy number of the kernel for each policy, from
// foundation/os/SchedWords.h, or -1 for a value outside the enumeration.
[[nodiscard]] consteval int sched_policy_constant(SchedulerPolicy_v policy) noexcept {
    switch (policy) {
        case SchedulerPolicy_v::Idle:
            return ::foundation::os::kSchedIdle;
        case SchedulerPolicy_v::Batch:
            return ::foundation::os::kSchedBatch;
        case SchedulerPolicy_v::Other:
            return ::foundation::os::kSchedNormal;
        case SchedulerPolicy_v::RoundRobin:
            return ::foundation::os::kSchedRoundRobin;
        case SchedulerPolicy_v::Fifo:
            return ::foundation::os::kSchedFifo;
        case SchedulerPolicy_v::Deadline:
            return ::foundation::os::kSchedDeadline;
        default:
            return -1;
    }
}

// The system call that sets a policy: sched_setattr for the policy
// SCHED_DEADLINE, which takes a budget, and sched_setscheduler for each other
// policy.  The frame mint of a policy takes the grant key of this call.
template <SchedulerPolicy_v Policy>
inline constexpr sc::SyscallId policy_call_v =
    Policy == SchedulerPolicy_v::Deadline ? sc::SyscallId::sched_setattr : sc::SyscallId::sched_setscheduler;

// True when Call is the system call that sets Policy.  The frame mint of a
// policy deduces the call from the type of its key and asks this concept, so
// each overload of the mint orders by its constraints alone.
template <sc::SyscallId Call, SchedulerPolicy_v Policy>
concept SetsPolicy = Call == policy_call_v<Policy>;

// Scheduling door.  Each function issues its one system call for the
// calling thread through foundation::os::raw_syscall, and gives the error of
// the kernel.  The bodies are in src/fixy/os/Sched.cpp, which includes no
// header of the kernel and no header of the C library.  A function that
// issues one system call name out of line has the name name_sys (the
// affinity door of fixy/os/CpuPinned.h).

// Sets the policy of the calling thread, with the real-time priority that
// SCHED_FIFO and SCHED_RR read and that each other policy needs as zero.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
sched_setscheduler_sys(::fixy::GrantKey<sc::SyscallId::sched_setscheduler> key, int policy, int rt_priority) noexcept;

// Sets the scheduling attributes of the calling thread.  The door writes the
// field size itself, so the kernel reads the first published struct
// sched_attr.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
sched_setattr_sys(::fixy::GrantKey<sc::SyscallId::sched_setattr> key,
                  ::foundation::os::KernelSchedAttr const& attributes) noexcept;

// The scheduling attributes of the calling thread, in the layout of the
// first published struct sched_attr.
[[nodiscard]] ::foundation::core::Result<::foundation::os::KernelSchedAttr, ::foundation::os::Errno>
sched_getattr_sys(::fixy::GrantKey<sc::SyscallId::sched_getattr> key) noexcept;

// Gives the CPU of the calling thread to another thread that can run there,
// such as the thread that a cold wait waits for.  A thread that is alone on its
// CPU returns at once, so a loop of yields holds the CPU as a spin does.
void sched_yield_sys(::fixy::GrantKey<sc::SyscallId::sched_yield> key) noexcept;

// The attributes of the policy SCHED_DEADLINE, with its budget in
// nanoseconds.
[[nodiscard]] constexpr ::foundation::os::KernelSchedAttr
deadline_attributes(std::uint64_t runtime_ns, std::uint64_t deadline_ns, std::uint64_t period_ns) noexcept {
    ::foundation::os::KernelSchedAttr attributes{};
    attributes.policy = static_cast<std::uint32_t>(::foundation::os::kSchedDeadline);
    attributes.runtime_ns = runtime_ns;
    attributes.deadline_ns = deadline_ns;
    attributes.period_ns = period_ns;
    return attributes;
}

// Sets the nice value of the calling thread.  On Linux, the target of the
// call is the thread, and not each thread of the process.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
setpriority_sys(::fixy::GrantKey<sc::SyscallId::setpriority> key, int nice) noexcept;

template <SchedulerPolicy_v Policy>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
apply_scheduler_policy(::fixy::GrantKey<policy_call_v<Policy>> key, int rt_priority, std::uint64_t runtime_ns,
                       std::uint64_t deadline_ns, std::uint64_t period_ns) noexcept {
    if constexpr (Policy == SchedulerPolicy_v::Deadline) {
        return sched_setattr_sys(key, deadline_attributes(runtime_ns, deadline_ns, period_ns));
    } else {
        return sched_setscheduler_sys(key, sched_policy_constant(Policy), rt_priority);
    }
}

// The borrow of a proof that the body of a scheduling frame takes (the
// scheduling frames).  The brand is the brand of the frame.
template <class Proof, class Brand>
using ProofRef = ::foundation::core::Ref<Proof const, Brand>;

// The result of a body for the borrow of a proof.
template <class Body, class Proof, class Brand>
using frame_result_t = ::foundation::linear::lent_result_t<Body&&, ProofRef<Proof, Brand>>;

// A body of a frame: it takes the borrow of the proof, it does not throw, and
// it passes the gates of a body (FrameGates of foundation/core/DoorGates.h):
// it holds no linear value by value, and it stores no borrow outside the
// frame.  The proof ends with the frame, so a borrow of it in a capture would
// name an object that no longer exists.
template <class Body, class Proof, class Brand>
concept SchedFrameBody =
    ::foundation::linear::LentNothrowCall<Body&&, ProofRef<Proof, Brand>> && ::foundation::core::FrameGates<Body>;

// A body of a frame that holds a linear value by value (LinearBody of
// foundation/core/DoorGates.h): the linear twin of each frame mint binds to
// it.  The test reads no call, as the twin of call_lent does.
template <class Body, class Proof, class Brand>
concept SchedLinearFrameBody = ::foundation::core::LinearBody<Body>;

// A body of a frame that holds no linear value and stores a borrow outside
// the frame (StoringBody of foundation/core/DoorGates.h): the store twin of
// each frame mint binds to it.
template <class Body, class Proof, class Brand>
concept SchedStoringFrameBody =
    ::foundation::core::StoringBody<Body> && ::foundation::linear::LentCall<Body&&, ProofRef<Proof, Brand>>;

// A body whose result leaves the frame: void, or a value that holds no
// borrow, names no brand of the frame, and a Result holds.
template <class Body, class Proof, class Brand>
concept SchedFrameLeaves =
    SchedFrameBody<Body, Proof, Brand> && ::foundation::core::FrameResult<frame_result_t<Body, Proof, Brand>, Brand>
    && ::foundation::core::ChoicePayload<::foundation::core::body_value_t<frame_result_t<Body, Proof, Brand>>>;

// Gives the borrow of the proof to body, and gives the value of the frame.
// The frame door of SchedProofDoor makes the borrow with the brand of the
// frame.
template <class Brand, class Proof, class Body>
[[nodiscard]] ::foundation::core::body_value_t<frame_result_t<Body, Proof, Brand>>
run_frame_(ProofRef<Proof, Brand> const lent, Body&& body) noexcept {
    if constexpr (std::is_void_v<frame_result_t<Body, Proof, Brand>>) {
        ::foundation::linear::call_lent(static_cast<Body&&>(body), lent);
        return ::foundation::core::Unit{};
    } else {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), lent);
    }
}

}  // namespace detail

// CtxFitsAffinityMint is in fixy/os/CpuPinned.h with mint_affinity's
// declaration, because the proof names that mint as its sole friend and
// a friend must already have been declared.  The
// definition below names the gate as ::fixy::CtxFitsAffinityMint, the
// spelling of the declaration.

// The second conjunct is not a restatement of the enum's own range,
// though it reads like one.  It is the
// only compile-time rejection of a policy outside the enum: SchedClass
// accepts any SchedulerPolicy_v value, including a cast one, and renders
// it as the At<?> sentinel.  Without this conjunct,
// mint_scheduler_policy<static_cast<SchedulerPolicy_v>(200)> compiles,
// calls sched_setscheduler with a policy of -1, and turns a compile
// error into a runtime EINVAL.  Two pins in the check file of this
// header witness both arms.
//
// The first conjunct is the scheduling-authority gate every door here
// shares.  The rationale is written once, on the concept, in
// fixy/os/CpuPinned.h.
template <typename Ctx, SchedulerPolicy_v Policy>
concept CtxFitsSchedPolicyMint = CtxFitsRuntimeAffinity<Ctx> && (detail::sched_policy_constant(Policy) >= 0);

// The [-20, 19] bound here reads like a restatement of the one on
// SchedPriority<Nice>.  It is not.  The mint names SchedPriority<Nice>
// in its return type, so without this conjunct an out-of-range nice
// reaches that return type during substitution, and a constraint
// failure on a class template is not in the immediate context of the
// function template.  GCC 16 reports it as a hard error rather than
// discarding the candidate, so the call site cannot recover and no
// overload set can absorb it.  Measured, not reasoned: the deletion was
// written, compiled, and reverted on the diagnostic.
//
// The first conjunct is the shared scheduling-authority gate, as above.
template <typename Ctx, int Nice>
concept CtxFitsPriorityMint = CtxFitsRuntimeAffinity<Ctx> && (Nice >= -20 && Nice <= 19);

// The real-time priority that a policy takes.  SCHED_FIFO and SCHED_RR take
// a priority from 1 to 99, the bounds that sched_get_priority_min and
// sched_get_priority_max give on Linux.  Each other policy takes zero.  So a
// priority that the policy does not take is a compile error, and not the
// EINVAL of the kernel.
template <SchedulerPolicy_v Policy, std::uint8_t RtPriority>
concept RealTimePriorityFits = ((Policy == SchedulerPolicy_v::Fifo || Policy == SchedulerPolicy_v::RoundRobin)
                                    ? (RtPriority >= 1 && RtPriority <= 99)
                                    : RtPriority == 0);

// The definition of the mint declared in fixy/os/CpuPinned.h.  It lives
// here, beside the other scheduling mints, and it is the sole friend of
// CpuPinned's only constructor.  The default template argument belongs
// to the declaration and must not be repeated, and the requires-clause
// is spelled exactly as it is there so the two match.
//
// This is the one door that earns a CpuPinned.  The proof comes back
// only after sched_setaffinity returned 0 for this same mask, and no
// other path to one exists.
template <AffinityMask Mask, PinningPosture Posture, eff::IsCtx Ctx>
    requires ::fixy::CtxFitsAffinityMint<Ctx, Posture>
[[nodiscard]] ::foundation::core::Result<sf::CpuPinned<Mask, Posture, sf::PinProofUnit>, ::foundation::os::Errno>
mint_affinity(Ctx const&, ::fixy::GrantKey<sc::SyscallId::sched_setaffinity> key) noexcept {
    CRUCIBLE_TRY(pin_event, sf::detail::sched_setaffinity_sys(key, Mask));
    return sf::CpuPinned<Mask, Posture, sf::PinProofUnit>{0, pin_event};
}

// The proof of a policy.  The proof holds the real-time priority as its
// value, which peek() gives.
template <SchedulerPolicy_v Policy, std::uint64_t RuntimeNs, std::uint64_t DeadlineNs, std::uint64_t PeriodNs>
using PolicyProof = sf::SchedClass<Policy, ProofUnit, RuntimeNs, DeadlineNs, PeriodNs>;

// The value of a frame whose body takes the borrow of Proof.
template <class Body, class Proof, class Brand>
using frame_value_of_t = ::foundation::core::body_value_t<detail::frame_result_t<Body, Proof, Brand>>;

// The result of a scheduling frame: the value of the frame, or the error of
// the call that sets the policy or the nice value.
template <class Body, class Proof, class Brand>
using frame_result_of_t = ::foundation::core::Result<frame_value_of_t<Body, Proof, Brand>, ::foundation::os::Errno>;

// Deadline admission requires runtime < deadline <= period. The SchedClass
// proof asserts that ordering, so a budget that violates it is a compile
// error inside the mint and needs no separate concept.
//
// The two frame mints below set the policy or the nice value of the calling
// thread, and lend the proof to body (the scheduling frames).  The proof
// exists only inside the frame.  The policy and the nice value stay in force
// after the frame ends.  The pack Refused takes each explicit template
// argument after the named ones and refuses it, so no caller names the brand
// of the frame.
//
// They are declared here and defined after SchedProofDoor, which names each
// one as a friend.  The default arguments belong to this declaration.
template <SchedulerPolicy_v Policy, std::uint8_t RtPriority = 0, std::uint64_t RuntimeNs = 0,
          std::uint64_t DeadlineNs = 0, std::uint64_t PeriodNs = 0, class... Refused, eff::IsCtx Ctx,
          sc::SyscallId Call, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires CtxFitsSchedPolicyMint<Ctx, Policy> && detail::SetsPolicy<Call, Policy>
          && ::foundation::core::NamesNoArgument<Refused...> && RealTimePriorityFits<Policy, RtPriority>
          && detail::SchedFrameLeaves<Body, PolicyProof<Policy, RuntimeNs, DeadlineNs, PeriodNs>, Fresh>
[[nodiscard]] ::foundation::core::scope_result_t<
    Fresh, frame_result_of_t<Body, PolicyProof<Policy, RuntimeNs, DeadlineNs, PeriodNs>, Fresh>>
mint_scheduler_policy(Ctx const&, ::fixy::GrantKey<Call> key, Body&& body) noexcept;

template <int Nice, class... Refused, eff::IsCtx Ctx, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires CtxFitsPriorityMint<Ctx, Nice> && ::foundation::core::NamesNoArgument<Refused...>
          && detail::SchedFrameLeaves<Body, SchedPriority<Nice>, Fresh>
[[nodiscard]] ::foundation::core::scope_result_t<Fresh, frame_result_of_t<Body, SchedPriority<Nice>, Fresh>>
mint_priority(Ctx const&, ::fixy::GrantKey<sc::SyscallId::setpriority> key, Body&& body) noexcept;

// A body that passes the gates of a frame and that the mint refuses binds to
// these two overloads, so the refusal gives its reason: its result does not
// leave the frame, or it does not take the borrow of the proof with no throw.
// The proof ends with the frame, so a result that holds a borrow, an address
// or the brand of the frame names an object that no longer exists.  The
// overloads state the gates alone and read no call of the body.  For a correct
// body the mint and the overload bind, and the compiler takes the mint,
// because its constraints contain those of the overload.  So a call of the
// mint instantiates its body one time (FrameBody of foundation/core/Region.h).
template <SchedulerPolicy_v Policy, std::uint8_t RtPriority = 0, std::uint64_t RuntimeNs = 0,
          std::uint64_t DeadlineNs = 0, std::uint64_t PeriodNs = 0, class... Refused, eff::IsCtx Ctx,
          sc::SyscallId Call, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires CtxFitsSchedPolicyMint<Ctx, Policy> && detail::SetsPolicy<Call, Policy>
              && ::foundation::core::NamesNoArgument<Refused...> && RealTimePriorityFits<Policy, RtPriority>
              && ::foundation::core::FrameGates<Body>
void mint_scheduler_policy(Ctx const&, ::fixy::GrantKey<Call> key, Body&& body) =
    delete("a body of a scheduling frame takes the borrow of the proof with no throw, and the result of a scheduling "
           "frame leaves the frame, so it holds no reference and no address, and it names no brand of the frame: the "
           "proof ends with the frame, so give a plain value");

template <int Nice, class... Refused, eff::IsCtx Ctx, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires CtxFitsPriorityMint<Ctx, Nice> && ::foundation::core::NamesNoArgument<Refused...>
              && ::foundation::core::FrameGates<Body>
void mint_priority(Ctx const&, ::fixy::GrantKey<sc::SyscallId::setpriority> key, Body&& body) =
    delete("a body of a scheduling frame takes the borrow of the proof with no throw, and the result of a scheduling "
           "frame leaves the frame, so it holds no reference and no address, and it names no brand of the frame: the "
           "proof ends with the frame, so give a plain value");

// A body that holds a linear value by value binds to these overloads, so the
// refusal gives its reason.
template <SchedulerPolicy_v Policy, std::uint8_t RtPriority = 0, std::uint64_t RuntimeNs = 0,
          std::uint64_t DeadlineNs = 0, std::uint64_t PeriodNs = 0, class... Refused, eff::IsCtx Ctx,
          sc::SyscallId Call, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires CtxFitsSchedPolicyMint<Ctx, Policy> && detail::SetsPolicy<Call, Policy>
              && ::foundation::core::NamesNoArgument<Refused...>
              && detail::SchedLinearFrameBody<Body, PolicyProof<Policy, RuntimeNs, DeadlineNs, PeriodNs>, Fresh>
void mint_scheduler_policy(Ctx const&, ::fixy::GrantKey<Call> key, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

template <int Nice, class... Refused, eff::IsCtx Ctx, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires CtxFitsPriorityMint<Ctx, Nice> && ::foundation::core::NamesNoArgument<Refused...>
              && detail::SchedLinearFrameBody<Body, SchedPriority<Nice>, Fresh>
void mint_priority(Ctx const&, ::fixy::GrantKey<sc::SyscallId::setpriority> key,
                   Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that holds no linear value and stores a borrow outside the frame
// binds to these overloads, so the refusal gives its reason.  The proof ends
// with the frame, so a kept borrow of it would name no object.
template <SchedulerPolicy_v Policy, std::uint8_t RtPriority = 0, std::uint64_t RuntimeNs = 0,
          std::uint64_t DeadlineNs = 0, std::uint64_t PeriodNs = 0, class... Refused, eff::IsCtx Ctx,
          sc::SyscallId Call, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires CtxFitsSchedPolicyMint<Ctx, Policy> && detail::SetsPolicy<Call, Policy>
              && ::foundation::core::NamesNoArgument<Refused...>
              && detail::SchedStoringFrameBody<Body, PolicyProof<Policy, RuntimeNs, DeadlineNs, PeriodNs>, Fresh>
void mint_scheduler_policy(Ctx const&, ::fixy::GrantKey<Call> key, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

template <int Nice, class... Refused, eff::IsCtx Ctx, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires CtxFitsPriorityMint<Ctx, Nice> && ::foundation::core::NamesNoArgument<Refused...>
              && detail::SchedStoringFrameBody<Body, SchedPriority<Nice>, Fresh>
void mint_priority(Ctx const&, ::fixy::GrantKey<sc::SyscallId::setpriority> key,
                   Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

}  // namespace fixy::sched

namespace foundation::core {

// The door of the frames of a scheduling proof to the door of a Ref (the doors
// of the owners above foundation/core/Ref.h).  Its one member is private, and
// SchedProofDoor of fixy/os/Sched.h is its one friend.  The invariant: the
// frame door builds a proof in its own frame after the syscall returned, and
// lends it to the body with the scope brand of the call of the frame mint.
// So the Ref names a live proof for the call of the body, and the brand does
// not leave the frame.  A home owner row of utils/rule-table.txt keeps this
// definition in this header.
class SchedProofRefDoor final : ::foundation::NoObject<SchedProofRefDoor> {
    friend class ::fixy::sched::SchedProofDoor;

    // The proof of a frame, as a Ref of the brand of the frame.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

}  // namespace foundation::core

namespace fixy::sched {

// The door to the two scheduling proofs.  No object of it exists.  It is
// the authority of the key that the constructor of SchedClass and of
// SchedPriority takes, so only its members build that key.  Its members
// are private, and its two friends are the frame mints above, which call a
// member only after their syscall returned.  Each member builds its proof
// in its own frame and lends it to the body, because a proof neither copies
// nor moves.
//
// The trailing return types are necessary: fixy/os/CpuPinned.h gives the
// parse reason.
class SchedProofDoor final : ::foundation::NoObject<SchedProofDoor> {
    template <SchedulerPolicy_v FriendPolicy, std::uint8_t FriendRtPriority, std::uint64_t FriendRuntimeNs,
              std::uint64_t FriendDeadlineNs, std::uint64_t FriendPeriodNs, class... FriendRefused,
              eff::IsCtx FriendCtx, sc::SyscallId FriendCall, class FriendBody,
              ::foundation::brand::IsBrand FriendFresh>
        requires CtxFitsSchedPolicyMint<FriendCtx, FriendPolicy> && detail::SetsPolicy<FriendCall, FriendPolicy>
              && ::foundation::core::NamesNoArgument<FriendRefused...>
              && RealTimePriorityFits<FriendPolicy, FriendRtPriority>
              && detail::SchedFrameLeaves<FriendBody,
                                          PolicyProof<FriendPolicy, FriendRuntimeNs, FriendDeadlineNs, FriendPeriodNs>,
                                          FriendFresh>
    friend auto mint_scheduler_policy(FriendCtx const&, ::fixy::GrantKey<FriendCall>, FriendBody&&) noexcept
        -> ::foundation::core::scope_result_t<
            FriendFresh,
            frame_result_of_t<FriendBody, PolicyProof<FriendPolicy, FriendRuntimeNs, FriendDeadlineNs, FriendPeriodNs>,
                              FriendFresh>>;

    template <int FriendNice, class... FriendRefused, eff::IsCtx FriendCtx, class FriendBody,
              ::foundation::brand::IsBrand FriendFresh>
        requires CtxFitsPriorityMint<FriendCtx, FriendNice> && ::foundation::core::NamesNoArgument<FriendRefused...>
              && detail::SchedFrameLeaves<FriendBody, SchedPriority<FriendNice>, FriendFresh>
    friend auto mint_priority(FriendCtx const&, ::fixy::GrantKey<sc::SyscallId::setpriority>, FriendBody&&) noexcept
        -> ::foundation::core::scope_result_t<FriendFresh,
                                              frame_result_of_t<FriendBody, SchedPriority<FriendNice>, FriendFresh>>;

    using key_ = ::foundation::algebra::grade_key<SchedProofDoor>;

    template <class Proof, class Brand, class Body, class... Arguments>
    [[nodiscard]] static frame_value_of_t<Body, Proof, Brand> frame_(Body&& body, Arguments... arguments) noexcept {
        const key_ key{};
        Proof const proof{key, arguments...};
        return detail::run_frame_<Brand>(::foundation::core::SchedProofRefDoor::lend_<Brand>(proof),
                                         static_cast<Body&&>(body));
    }
};

template <SchedulerPolicy_v Policy, std::uint8_t RtPriority, std::uint64_t RuntimeNs, std::uint64_t DeadlineNs,
          std::uint64_t PeriodNs, class... Refused, eff::IsCtx Ctx, sc::SyscallId Call, class Body,
          ::foundation::brand::IsBrand Fresh>
    requires CtxFitsSchedPolicyMint<Ctx, Policy> && detail::SetsPolicy<Call, Policy>
          && ::foundation::core::NamesNoArgument<Refused...> && RealTimePriorityFits<Policy, RtPriority>
          && detail::SchedFrameLeaves<Body, PolicyProof<Policy, RuntimeNs, DeadlineNs, PeriodNs>, Fresh>
[[nodiscard]] ::foundation::core::scope_result_t<
    Fresh, frame_result_of_t<Body, PolicyProof<Policy, RuntimeNs, DeadlineNs, PeriodNs>, Fresh>>
mint_scheduler_policy(Ctx const&, ::fixy::GrantKey<Call> key, Body&& body) noexcept {
    CRUCIBLE_TRY(_, detail::apply_scheduler_policy<Policy>(key, RtPriority, RuntimeNs, DeadlineNs, PeriodNs));
    return SchedProofDoor::frame_<PolicyProof<Policy, RuntimeNs, DeadlineNs, PeriodNs>, Fresh>(
        static_cast<Body&&>(body), ProofUnit{RtPriority});
}

// The nice value is a value of the calling thread, not of the whole process
// (setpriority_sys).
template <int Nice, class... Refused, eff::IsCtx Ctx, class Body, ::foundation::brand::IsBrand Fresh>
    requires CtxFitsPriorityMint<Ctx, Nice> && ::foundation::core::NamesNoArgument<Refused...>
          && detail::SchedFrameLeaves<Body, SchedPriority<Nice>, Fresh>
[[nodiscard]] ::foundation::core::scope_result_t<Fresh, frame_result_of_t<Body, SchedPriority<Nice>, Fresh>>
mint_priority(Ctx const&, ::fixy::GrantKey<sc::SyscallId::setpriority> key, Body&& body) noexcept {
    CRUCIBLE_TRY(_, detail::setpriority_sys(key, Nice));
    return SchedProofDoor::frame_<SchedPriority<Nice>, Fresh>(static_cast<Body&&>(body));
}

using ::fixy::mint_thread_name;

// The affinity mask of the calling thread, or the error of the kernel.  The
// read changes nothing, and it records no pin event.  It is not a mint,
// because it gives a fact of the kernel and no authority.  Its gate is the
// gate of the other affinity doors, CtxFitsRuntimeAffinity in
// fixy/os/CpuPinned.h.
template <eff::IsCtx Ctx>
    requires CtxFitsRuntimeAffinity<Ctx>
[[nodiscard]] ::foundation::core::Result<AffinityMask, ::foundation::os::Errno>
read_affinity(Ctx const&, ::fixy::GrantKey<sc::SyscallId::sched_getaffinity> key) noexcept {
    return sf::detail::sched_getaffinity_sys(key);
}

// The gate of the read of the current CPU: a context that owns Nondet.  The
// scheduler can move the thread to another CPU at each instruction, so two
// reads can give two CPUs with no change of the program.
template <typename Ctx>
concept CtxFitsCurrentCpuRead = eff::IsCtx<Ctx> && eff::CtxOwnsCapability<Ctx, eff::Effect::Nondet>;

// The CPU on which the calling thread runs at the read, or none when the
// kernel gives no CPU.  The thread can run on another CPU right after the
// read, unless a pin holds it to that one CPU.  The read changes nothing, and
// it records no pin event.  It is not a mint, because it gives a fact of the
// kernel and no authority.  Complexity: one call of the getcpu of the vDSO, or
// one getcpu system call where the vDSO gives none (foundation/os/Vdso.h).
template <eff::IsCtx Ctx>
    requires CtxFitsCurrentCpuRead<Ctx>
[[nodiscard]] ::foundation::core::Option<CpuIndex> read_current_cpu(Ctx const&) noexcept {
    return ::foundation::os::read_current_cpu_place().match(
        [](::foundation::os::CpuPlace place) noexcept {
            return ::foundation::core::Option<CpuIndex>::some(CpuIndex{place.cpu});
        },
        [](::foundation::os::Errno) noexcept {
            return ::foundation::core::Option<CpuIndex>{::foundation::core::none};
        });
}

// The scheduling attributes of the calling thread: the policy, the flags, the
// nice value, the real-time priority and the deadline budget.  The read
// changes nothing.  An older kernel than 3.14 gives enosys.  The gate is the
// gate of the other scheduling doors.
template <eff::IsCtx Ctx>
    requires CtxFitsRuntimeAffinity<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::os::KernelSchedAttr, ::foundation::os::Errno>
read_sched_attributes(Ctx const&, ::fixy::GrantKey<sc::SyscallId::sched_getattr> key) noexcept {
    return detail::sched_getattr_sys(key);
}

// Sets the scheduling attributes of the calling thread.  A real-time policy,
// the deadline policy and a lower nice value need CAP_SYS_NICE, and an
// unprivileged thread gets eperm.  Attributes that read_sched_attributes gave
// put the thread back in the state of that read.  This is not a mint: no
// proof claims the attributes after the call.
template <eff::IsCtx Ctx>
    requires CtxFitsRuntimeAffinity<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
apply_sched_attributes(Ctx const&, ::fixy::GrantKey<sc::SyscallId::sched_setattr> key,
                       ::foundation::os::KernelSchedAttr const& attributes) noexcept {
    return detail::sched_setattr_sys(key, attributes);
}

namespace detail {

// The mask that one pin replaced, or no mask: the state of a PriorAffinity and of
// a HeldAffinity.
class ReplacedMask final {
public:
    // Holds no mask: the call asked for no pin.
    explicit ReplacedMask(::fixy::GrantKey<sc::SyscallId::sched_setaffinity> set_key) noexcept : set_key_{set_key} {}
    ReplacedMask(::fixy::GrantKey<sc::SyscallId::sched_setaffinity> set_key, AffinityMask const& mask) noexcept
        : mask_{mask}, owner_{::foundation::core::calling_thread_identity()}, is_held_{true}, set_key_{set_key} {}

    [[nodiscard]] bool is_held() const noexcept { return is_held_; }

    void forget() noexcept { is_held_ = false; }

    // The state for a new holder.  This one holds no mask after the call, so one
    // pin is restored at most one time.
    [[nodiscard]] ReplacedMask take() noexcept {
        ReplacedMask const taken{*this};
        forget();
        return taken;
    }

    // Gives the thread its mask back.  The body is in src/fixy/os/Sched.cpp, so a
    // caller pays one call and holds no copy of the mask or of the door.
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> restore() noexcept;

private:
    AffinityMask mask_{};
    // The identity of the thread that pinned (foundation/core/Atomic.h), or
    // no thread.
    ::foundation::core::ThreadIdentity owner_ = ::foundation::core::ThreadIdentity::no_thread;
    bool is_held_ = false;
    // The grant key of the pin, which restore() gives to the recording door.
    // Each constructor sets it from the key of the door that pinned.
    ::fixy::GrantKey<sc::SyscallId::sched_setaffinity> set_key_;
};

}  // namespace detail

// A pin that lasts as long as a scope: its end gives the thread the mask that the
// pin replaced.  Only PriorAffinity::hold() builds one.  It is not linear, because
// its end has a meaning, so a class can keep it as a member and an Option can hold
// it.  A holder that moves empties its source.
//
// The pin belongs to the thread that made it, so the class states thread_bound{} of
// foundation/Transfer.h, and no body of a thread door takes it to another thread.  An
// end on another thread, which only raw code reaches, changes nothing and tells
// nobody: the recording door sets the mask of the calling thread only.  restore()
// gives the mask back earlier and gives the error.
//
// Two pins of one scope end in the reverse order, so the first mask comes back last.
// There is no assignment: it would give back the first mask, and the end would then
// set the mask between the two pins.
class [[nodiscard]][[= ::foundation::transfer::thread_bound{}]] HeldAffinity final {
public:
    HeldAffinity(const HeldAffinity&) = delete("a copy would restore one prior mask two times");
    HeldAffinity& operator=(const HeldAffinity&) = delete("a copy would restore one prior mask two times");
    HeldAffinity& operator=(HeldAffinity&&) =
        delete("an assignment would leave the thread on the mask between two pins: give each pin a holder of its own");
    HeldAffinity(HeldAffinity&& other) noexcept : replaced_{other.replaced_.take()} {}
    ~HeldAffinity() { static_cast<void>(replaced_.restore()); }

    // A second restore changes nothing.
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> restore() noexcept {
        return replaced_.restore();
    }

private:
    explicit HeldAffinity(detail::ReplacedMask const& replaced) noexcept : replaced_{replaced} {}
    friend class PriorAffinity;

    detail::ReplacedMask replaced_;
};

class PriorAffinityDoor;

// The affinity mask that one pin of apply_affinity_to_mask replaced, and the
// authority to put it back.  Only that door builds one, from the mask that
// it read before its pin, so the authority to restore is the authority of
// the pin.  restore() goes through the recording door of fixy/os/CpuPinned.h,
// so a proof of the pin stops being in force.
//
// The mask belongs to the thread that pinned.  restore() on another thread
// changes nothing and returns EPERM, because the recording door sets the
// mask of the calling thread only.  A move takes the mask from the source, so
// one pin is restored at most one time.
//
// The class is linear, and it ends through one of three doors: restore() gives the
// thread its mask back, hold() gives it back at the end of a scope, and keep() lets
// the pin stay and forgets the mask.  A drop would keep the pin with no word of the
// caller.  An assignment over a held mask would lose the first mask of the thread, so
// there is none.
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]] PriorAffinity final {
public:
    PriorAffinity(const PriorAffinity&) = delete("a copy would restore one prior mask two times");
    PriorAffinity& operator=(const PriorAffinity&) = delete("a copy would restore one prior mask two times");
    PriorAffinity& operator=(PriorAffinity&&) = delete(
        "an assignment would lose the mask that this object holds: end it with restore(), hold() or keep() first, "
        "and give the new mask a name of its own");
    PriorAffinity(PriorAffinity&& other) noexcept : replaced_{other.replaced_.take()} {}
    ~PriorAffinity() = default;

    // False for a call that asked for no pin, and after a move or a restore.
    [[nodiscard]] bool is_held() const noexcept { return replaced_.is_held(); }

    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> restore() && noexcept {
        return replaced_.restore();
    }

    // The pin stays until the end of the HeldAffinity.
    [[nodiscard]] HeldAffinity hold() && noexcept { return HeldAffinity{replaced_.take()}; }

    // The pin stays for the rest of the thread, and the prior mask is forgotten.
    void keep() && noexcept { replaced_.forget(); }

private:
    // Holds no mask: the call asked for no pin.
    explicit PriorAffinity(::fixy::GrantKey<sc::SyscallId::sched_setaffinity> set_key) noexcept : replaced_{set_key} {}
    PriorAffinity(::fixy::GrantKey<sc::SyscallId::sched_setaffinity> set_key, AffinityMask const& mask) noexcept
        : replaced_{set_key, mask} {}

    // The door below is the one friend.  A friend function with a result of
    // this class would name the class before it is complete, and the Result
    // of the base needs a complete payload.
    friend class PriorAffinityDoor;

    detail::ReplacedMask replaced_;
};

template <eff::IsCtx Ctx>
    requires CtxFitsRuntimeAffinity<Ctx>
[[nodiscard]] auto apply_affinity_to_mask(Ctx const&, ::fixy::GrantKey<sc::SyscallId::sched_getaffinity> read_key,
                                          ::fixy::GrantKey<sc::SyscallId::sched_setaffinity> set_key,
                                          AffinityMask mask) noexcept
    -> ::foundation::core::Result<PriorAffinity, ::foundation::os::Errno>;

// The door of a prior mask.  No object of it exists.  Its members are
// private, and its one friend is apply_affinity_to_mask, so only that door
// builds a PriorAffinity.
class PriorAffinityDoor final : ::foundation::NoObject<PriorAffinityDoor> {
    template <eff::IsCtx FriendCtx>
        requires CtxFitsRuntimeAffinity<FriendCtx>
    friend auto apply_affinity_to_mask(FriendCtx const&, ::fixy::GrantKey<sc::SyscallId::sched_getaffinity> read_key,
                                       ::fixy::GrantKey<sc::SyscallId::sched_setaffinity> set_key,
                                       AffinityMask mask) noexcept
        -> ::foundation::core::Result<PriorAffinity, ::foundation::os::Errno>;

    // The result of a call that asked for no pin.
    [[nodiscard]] static PriorAffinity none_(::fixy::GrantKey<sc::SyscallId::sched_setaffinity> set_key) noexcept {
        return PriorAffinity{set_key};
    }

    // The mask that a pin of the calling thread replaced.
    [[nodiscard]] static PriorAffinity held_(::fixy::GrantKey<sc::SyscallId::sched_setaffinity> set_key,
                                             AffinityMask const& mask) noexcept {
        return PriorAffinity{set_key, mask};
    }
};

// The mask arrives at runtime, so no compile-time pinning proof can be
// produced. This is not a mint for that reason. Its gate is the one the
// three mints above read, CtxFitsRuntimeAffinity in fixy/os/CpuPinned.h.
//
// An empty mask asks for no pin, and the call changes nothing.  A pin
// goes through the same helper as mint_affinity, so it records a new pin
// event, and a proof of an earlier pin on this thread stops being in
// force.  The result holds the mask of the thread before the pin, or the
// error of the kernel.
//
// The door takes the grant key of each of its two system calls, and the
// prior mask keeps the key of the pin for its restore.
template <eff::IsCtx Ctx>
    requires CtxFitsRuntimeAffinity<Ctx>
[[nodiscard]] auto apply_affinity_to_mask(Ctx const&, ::fixy::GrantKey<sc::SyscallId::sched_getaffinity> read_key,
                                          ::fixy::GrantKey<sc::SyscallId::sched_setaffinity> set_key,
                                          AffinityMask mask) noexcept
    -> ::foundation::core::Result<PriorAffinity, ::foundation::os::Errno> {
    if (mask == AffinityMask{}) return PriorAffinityDoor::none_(set_key);
    CRUCIBLE_TRY(prior, sf::detail::sched_getaffinity_sys(read_key));
    CRUCIBLE_TRY(_, sf::detail::sched_setaffinity_sys(set_key, mask));
    return PriorAffinityDoor::held_(set_key, prior);
}

// The change of the mask of a thread that never takes its prior mask back, such
// as a thread of the base that takes the masks of its place at its start.  It
// reads no prior mask, so it is one system call where apply_affinity_to_mask is
// two.  The kernel refuses an empty mask with EINVAL, and a refused change changes
// nothing.  It records a pin event as that door does.
template <eff::IsCtx Ctx>
    requires CtxFitsRuntimeAffinity<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
change_affinity_to_mask(Ctx const&, ::fixy::GrantKey<sc::SyscallId::sched_setaffinity> set_key,
                        AffinityMask const& mask) noexcept {
    CRUCIBLE_TRY(_, sf::detail::sched_setaffinity_sys(set_key, mask));
    return ::foundation::core::Unit{};
}

// A pin to one CPU, through apply_affinity_to_mask.  An index past the last
// core of a mask is einval, and the call then changes nothing.
template <eff::IsCtx Ctx>
    requires CtxFitsRuntimeAffinity<Ctx>
[[nodiscard]] auto apply_affinity_to_cpu(Ctx const& ctx, ::fixy::GrantKey<sc::SyscallId::sched_getaffinity> read_key,
                                         ::fixy::GrantKey<sc::SyscallId::sched_setaffinity> set_key,
                                         CpuIndex cpu) noexcept
    -> ::foundation::core::Result<PriorAffinity, ::foundation::os::Errno> {
    for (AffinityMask const& mask : ::foundation::algebra::lattices::mask_of_cpu(cpu)) {
        return apply_affinity_to_mask(ctx, read_key, set_key, mask);
    }
    return ::foundation::core::err(::foundation::os::Errno::einval);
}

}  // namespace fixy::sched
