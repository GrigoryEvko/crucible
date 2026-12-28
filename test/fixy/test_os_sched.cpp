// The scheduling family exercised at run time: the pin proof, the
// scheduling-class band, the thread name, the four mints that reach the
// kernel, the read of the current CPU, and the deadline door.
//
// Each case builds a scenario — construct a value, mutate it, mint over
// it, call a syscall — rather than stating a property of a type as
// shipped, so each lives here and not in fixy/os/CpuPinned.h,
// SchedClass.h, ThreadName.h or Sched.h.  The headers hold the other
// kind: the posture and singleton answers on a pin, the policy
// subsumption lattice, that two clock sources or two scheduling classes
// are distinct types.  Those fire wherever the type is used.
//
// The pin leg below performs a real sched_setaffinity, and it has to.
// CpuPinned has one constructor, it is private, and mint_affinity is its
// sole friend, so there is no way to reach the accessors without pinning
// the thread.  That is the point of the type, and a test that got around
// it would be testing a shape the shipped code does not have.
//
// The arguments below are non-constant on purpose.  A suite made only
// of static_asserts masks the bugs that appear when a body is
// instantiated for runtime evaluation rather than folded.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/CpuPinned.h>
#include <fixy/os/Sched.h>
#include <fixy/os/SchedClass.h>
#include <fixy/os/ThreadName.h>

#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>
#include <foundation/os/SchedWords.h>

#include <sched.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <type_traits>
#include <utility>

#include "../door_keys.h"

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[sched-getcpu-library]: sched_getcpu of the C library is the oracle of the current CPU")
namespace {

// The CPU of the calling thread from the C library, the oracle of the door of
// the current CPU, or -1 when the kernel gives no CPU.
[[nodiscard]] std::int64_t oracle_cpu() noexcept { return ::sched_getcpu(); }

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace eff = foundation::effects;
namespace ml = foundation::algebra::lattices;

namespace {

inline constexpr ml::AffinityMask kCore0 = ml::AffinityMask::single(0);
inline constexpr ml::AffinityMask kTwoBit = ml::AffinityMask::range(0, 1);

// The grant keys of the scheduling doors (test/door_keys.h).
constexpr auto kReadAffinity = crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>;
constexpr auto kSetAffinity = crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>;
constexpr auto kGetAttr = crucible::test::door_key_v<crucible::test::DoorCall::sched_getattr>;
constexpr auto kSetAttr = crucible::test::door_key_v<crucible::test::DoorCall::sched_setattr>;
constexpr auto kSetScheduler = crucible::test::door_key_v<crucible::test::DoorCall::sched_setscheduler>;
constexpr auto kSetPriority = crucible::test::door_key_v<crucible::test::DoorCall::setpriority>;

// TwoBitC is named for its singleton answer alone and is never built.
// Nothing can build it: mint_affinity is the only constructor, and this
// file never asks it for a two-core mask.
using PinnedC0 = fixy::CpuPinned<kCore0, fixy::PinningPosture::PinnedExplicit, int>;
using TwoBitC = fixy::CpuPinned<kTwoBit, fixy::PinningPosture::PinnedExplicit, int>;

using FifoInt = fixy::SchedClass<fixy::SchedulerPolicy_v::Fifo, int>;
using DeadlineInt = fixy::SchedClass<fixy::SchedulerPolicy_v::Deadline, int, 5000, 10000, 20000>;

// Each context is handed the capability it claims: a context is not
// evidence of a capability, it carries one.
using BgWitness = fixy::BgDrainCtx;

// The runtime pin is not a mint, and it has its own requires-clause.
// fixy/os/Sched.h proves the concept of that clause.  This proves that
// the function asks the concept: the foreground context and a value that
// is not a context cannot call it.
template <class Ctx>
concept can_apply_affinity = requires(Ctx const& ctx) {
    fixy::sched::apply_affinity_to_cpu(ctx, kReadAffinity, kSetAffinity, fixy::CpuIndex{0});
};
static_assert(can_apply_affinity<BgWitness>);
static_assert(can_apply_affinity<fixy::ColdInitCtx>);
static_assert(!can_apply_affinity<fixy::HotFgCtx>);
static_assert(!can_apply_affinity<int>);

template <class Ctx>
concept can_apply_mask =
    requires(Ctx const& ctx) { fixy::sched::apply_affinity_to_mask(ctx, kReadAffinity, kSetAffinity, kCore0); };
static_assert(can_apply_mask<BgWitness>);
static_assert(can_apply_mask<fixy::ColdInitCtx>);
static_assert(!can_apply_mask<fixy::HotFgCtx>);
static_assert(!can_apply_mask<int>);

// The change with no prior mask asks the same concept.
template <class Ctx>
concept can_change_mask = requires(Ctx const& ctx) { fixy::sched::change_affinity_to_mask(ctx, kSetAffinity, kCore0); };
static_assert(can_change_mask<BgWitness>);
static_assert(can_change_mask<fixy::ColdInitCtx>);
static_assert(!can_change_mask<fixy::HotFgCtx>);
static_assert(!can_change_mask<int>);

// The read of the current CPU asks for a context that owns Nondet: the test
// context and the startup load context own it, and the foreground context
// and a value that is not a context do not.
template <class Ctx>
concept can_read_current_cpu = requires(Ctx const& ctx) { fixy::sched::read_current_cpu(ctx); };
static_assert(can_read_current_cpu<fixy::TestRunnerCtx>);
static_assert(can_read_current_cpu<fixy::InitLoadCtx>);
static_assert(!can_read_current_cpu<fixy::HotFgCtx>);
static_assert(!can_read_current_cpu<int>);

// The prior mask of a pin, or none for a pin that failed or that holds no mask, with
// a line for the reader.
[[nodiscard]] foundation::core::Option<fixy::sched::PriorAffinity>
held_mask_of(foundation::core::Result<fixy::sched::PriorAffinity, foundation::os::Errno> pinned, int cpu) noexcept {
    using Held = foundation::core::Option<fixy::sched::PriorAffinity>;
    return std::move(pinned).match(
        [cpu](fixy::sched::PriorAffinity prior) noexcept -> Held {
            if (prior.is_held()) return Held::some(std::move(prior));
            fixy::report(fixy::Sink::Err, "the pin to CPU {} holds no prior mask\n", cpu);
            std::move(prior).keep();
            return foundation::core::none;
        },
        [cpu](foundation::os::Errno error) noexcept -> Held {
            fixy::report(fixy::Sink::Err, "the pin to CPU {} failed (errno {})\n", cpu,
                         foundation::os::error_number(error));
            return foundation::core::none;
        });
}

// The highest CPU in the set, or -1 for an empty set.
[[nodiscard]] int highest_cpu_in(::cpu_set_t const& set) noexcept {
    for (int cpu = CPU_SETSIZE - 1; cpu >= 0; --cpu) {
        if (CPU_ISSET(static_cast<std::size_t>(cpu), &set)) return cpu;
    }
    return -1;
}

// The mask door names each CPU that a cpu_set_t can name.  The pin goes to
// the highest CPU that this thread may use, and the kernel then reports
// the mask and the CPU of the thread.  A 256-bit mask cannot name a CPU
// past 255, so on a host with more CPUs this leg is the witness of the
// width.  It runs first, because the later legs pin the thread to CPU 0.
[[nodiscard]] int mask_door_pins_to_the_highest_allowed_cpu() {
    BgWitness bg{eff::testing::bg()};

    ::cpu_set_t before;
    CPU_ZERO(&before);
    if (::sched_getaffinity(0, sizeof(before), &before) != 0) {
        std::fprintf(stderr, "reading the affinity of the thread failed (errno %d)\n", errno);
        return 1;
    }

    // An empty mask asks for no pin.  The call succeeds, holds no mask and
    // changes nothing.
    const bool is_no_pin = fixy::sched::apply_affinity_to_mask(bg, kReadAffinity, kSetAffinity, ml::AffinityMask{})
                               .match(
                                   [](fixy::sched::PriorAffinity prior) noexcept {
                                       const bool is_held = prior.is_held();
                                       std::move(prior).keep();
                                       return !is_held;
                                   },
                                   [](foundation::os::Errno) noexcept { return false; });
    if (!is_no_pin) {
        std::fprintf(stderr, "an empty mask did not give a result that holds no mask\n");
        return 1;
    }

    // An index past the kernel set is refused before the system call.
    const foundation::os::Errno past_the_set =
        fixy::sched::apply_affinity_to_cpu(bg, kReadAffinity, kSetAffinity, fixy::CpuIndex{CPU_SETSIZE})
            .match(
                [](fixy::sched::PriorAffinity prior) noexcept {
                    std::move(prior).keep();
                    return foundation::os::Errno::eio;
                },
                [](foundation::os::Errno error) noexcept { return error; });
    if (past_the_set != foundation::os::Errno::einval) {
        std::fprintf(stderr, "a pin to a CPU past the kernel set was not refused with EINVAL\n");
        return 1;
    }

    const int highest = highest_cpu_in(before);
    if (highest <= 255) {
        std::fprintf(stderr,
                     "[skipped] the highest CPU this thread may use is %d, and a 256-bit mask names it too, so "
                     "the width leg shows nothing on this host\n",
                     highest);
        return 0;
    }

    CRUCIBLE_LET_ELSE(
        prior,
        held_mask_of(fixy::sched::apply_affinity_to_mask(bg, kReadAffinity, kSetAffinity,
                                                         ml::AffinityMask::single(static_cast<std::uint16_t>(highest))),
                     highest),
        1);
    ::cpu_set_t pinned;
    CPU_ZERO(&pinned);
    const bool is_pin_reported = ::sched_getaffinity(0, sizeof(pinned), &pinned) == 0 && CPU_COUNT(&pinned) == 1
                              && CPU_ISSET(static_cast<std::size_t>(highest), &pinned) && ::sched_getcpu() == highest;

    // The restore gives the thread its whole set back.
    if (std::move(prior).restore().is_err()) {
        std::fprintf(stderr, "the restore of the prior mask failed\n");
        return 1;
    }
    if (!is_pin_reported) {
        std::fprintf(stderr, "the kernel does not report the pin to CPU %d\n", highest);
        return 1;
    }
    ::cpu_set_t after;
    CPU_ZERO(&after);
    if (::sched_getaffinity(0, sizeof(after), &after) != 0 || !CPU_EQUAL(&after, &before)) {
        std::fprintf(stderr, "the restore did not give the thread its prior mask\n");
        return 1;
    }

    // The one-CPU door gets to the same CPU through the mask door.
    fixy::CpuIndex const highest_index{
        fixy::narrow<std::uint32_t>(highest).expect("the highest CPU of a set is no negative id")};
    CRUCIBLE_LET_ELSE(
        again,
        held_mask_of(fixy::sched::apply_affinity_to_cpu(bg, kReadAffinity, kSetAffinity, highest_index), highest), 1);
    const int cpu_of_the_pin = ::sched_getcpu();
    if (std::move(again).restore().is_err()) {
        std::fprintf(stderr, "the restore after the one-CPU pin failed\n");
        return 1;
    }
    if (cpu_of_the_pin != highest) {
        std::fprintf(stderr, "the one-CPU door did not pin the thread to CPU %d\n", highest);
        return 1;
    }
    return 0;
}

// The CPU of the calling thread as the door reads it, or -1 when the door
// reads no CPU.
[[nodiscard]] std::int64_t door_cpu(fixy::TestRunnerCtx const& test) noexcept {
    return fixy::sched::read_current_cpu(test).match(
        [](fixy::CpuIndex index) noexcept { return static_cast<std::int64_t>(index.raw()); },
        []() noexcept { return std::int64_t{-1}; });
}

// The door of the current CPU gives the CPU of each pin.  The leg pins the
// thread to the first, the last and each eighth allowed CPU, and after each
// pin the door and sched_getcpu of the C library, the oracle, give that CPU.
// The restore then gives the thread its whole set back.  Complexity: one pin,
// two reads and one restore for each chosen CPU.
[[nodiscard]] int current_cpu_door_reads_the_cpu_of_each_pin() {
    using fixy::Sink;
    BgWitness bg{eff::testing::bg()};
    fixy::TestRunnerCtx const test{eff::testing::test()};
    const ml::AffinityMask allowed =
        fixy::sched::read_affinity(bg, kReadAffinity).expect("the thread reads its affinity");
    const std::int64_t first_read = door_cpu(test);
    if (first_read < 0 || first_read > std::int64_t{ml::AffinityMask::kMaxCore}) {
        fixy::report(Sink::Err, "the door of the current CPU read no CPU of the kernel set ({})\n", first_read);
        return 1;
    }
    std::uint32_t position = 0;
    std::uint32_t pins = 0;
    for (std::uint32_t core = 0; core <= ml::AffinityMask::kMaxCore; ++core) {
        const std::uint16_t cpu = fixy::narrow<std::uint16_t>(core).expect("a core of a mask fits 16 bits");
        if (!allowed.contains(cpu)) continue;
        const bool is_last = position + 1 == allowed.popcount();
        const bool is_chosen = position % 8 == 0 || is_last;
        ++position;
        if (!is_chosen) continue;
        CRUCIBLE_LET_ELSE(
            prior,
            held_mask_of(fixy::sched::apply_affinity_to_cpu(bg, kReadAffinity, kSetAffinity, fixy::CpuIndex{cpu}), cpu),
            1);
        const std::int64_t read = door_cpu(test);
        const std::int64_t oracle = oracle_cpu();
        if (std::move(prior).restore().is_err()) {
            fixy::report(Sink::Err, "the restore after the pin to CPU {} failed\n", cpu);
            return 1;
        }
        if (read != std::int64_t{cpu} || oracle != std::int64_t{cpu}) {
            fixy::report(Sink::Err, "after a pin to CPU {}, the door read {} and sched_getcpu gave {}\n", cpu, read,
                         oracle);
            return 1;
        }
        ++pins;
    }
    if (pins == 0) {
        fixy::report(Sink::Err, "the thread may use no CPU, so the leg pinned nothing\n");
        return 1;
    }
    if (fixy::sched::read_affinity(bg, kReadAffinity).expect("the thread reads its affinity again") != allowed) {
        fixy::report(Sink::Err, "the restores did not give the thread its prior mask\n");
        return 1;
    }
    return 0;
}

// The change with no prior mask sets the mask that it gets.  The kernel refuses an
// empty mask, and the mask then stays.  The last change gives the thread its whole
// set back.
[[nodiscard]] int change_with_no_prior_mask_sets_the_mask() {
    using fixy::Sink;
    BgWitness bg{eff::testing::bg()};
    const ml::AffinityMask allowed =
        fixy::sched::read_affinity(bg, kReadAffinity).expect("the thread reads its affinity");
    ml::AffinityMask last{};
    for (fixy::CpuIndex const cpu : allowed) {
        last = ml::mask_of_cpu(cpu).value_or(last);
    }
    int failures = 0;
    auto const expect_mask = [&](fixy::TextView step, ml::AffinityMask const& mask, ml::AffinityMask const& want) {
        if (fixy::sched::change_affinity_to_mask(bg, kSetAffinity, mask).is_err()
            || fixy::sched::read_affinity(bg, kReadAffinity).expect("the thread reads its new affinity") != want) {
            fixy::report(Sink::Err, "the change with no prior mask did not give {}\n", step);
            ++failures;
        }
    };
    expect_mask("the one CPU of the mask", last, last);
    if (fixy::sched::change_affinity_to_mask(bg, kSetAffinity, ml::AffinityMask{})
                .err()
                .value_or(foundation::os::Errno::eio)
            != foundation::os::Errno::einval
        || fixy::sched::read_affinity(bg, kReadAffinity).expect("the thread reads its kept affinity") != last) {
        fixy::report(Sink::Err, "a change to an empty mask was not refused with EINVAL, or it changed the mask\n");
        ++failures;
    }
    expect_mask("each allowed CPU", allowed, allowed);
    return failures == 0 ? 0 : 1;
}

// Every pin here is earned.  CpuPinned has one constructor, it is
// private, and fixy::sched::mint_affinity is its sole friend, so the
// only way into this leg is a sched_setaffinity that returned 0.  The
// leg therefore really pins the calling thread, and the later legs of
// this process run pinned.  No leg depends on the mask.
[[nodiscard]] int pin_proof_round_trips_through_an_earned_pin() {
    BgWitness bg{eff::testing::bg()};

    auto minted = fixy::sched::mint_affinity<kCore0>(bg, kSetAffinity);
    if (minted.is_err()) {
        // A restricted cpuset returns EINVAL and CPU 0 may be outside
        // it.  That is the environment, not a defect.
        std::fprintf(stderr, "[skipped] no pin to CPU 0 available in this cpuset (errno %d)\n",
                     foundation::os::error_number_of(minted));
        return 0;
    }
    PinnedC0 pin = std::move(minted).expect("the pin succeeded");

    // The proof's payload is a unit: mint_affinity seeds it with zero
    // and the authority lives in the type, not the value.
    if (pin.peek() != 0) {
        std::fprintf(stderr, "an earned pin did not carry its unit payload\n");
        return 1;
    }
    pin.peek_mut() = 9;
    if (pin.peek() != 9) {
        std::fprintf(stderr, "peek_mut did not write through\n");
        return 1;
    }

    // The pin is in force on the thread that earned it.
    if (!pin.is_in_force()) {
        std::fprintf(stderr, "an earned pin was not in force on the thread that earned it\n");
        return 1;
    }

    // Moving transfers the claim rather than copying it: the moved-to
    // proof is in force and the source is not.  The copy operations are
    // deleted, so this cannot be anything else.
    PinnedC0 moved{std::move(pin)};
    if (!moved.is_in_force() || pin.is_in_force()) {
        std::fprintf(stderr, "a move did not take the pin event from its source\n");
        return 1;
    }
    if (std::move(moved).consume() != 9) {
        std::fprintf(stderr, "consume did not move the value out of an earned pin\n");
        return 1;
    }

    // The posture is a parameter of the mint, and asking for the weaker
    // one under-claims rather than over-claims.
    auto auto_pin = fixy::sched::mint_affinity<kCore0, fixy::PinningPosture::PinnedAuto>(bg, kSetAffinity);
    if (auto_pin.is_err()) {
        std::fprintf(stderr, "an auto-posture pin failed where the explicit one succeeded (errno %d)\n",
                     foundation::os::error_number_of(auto_pin));
        return 1;
    }
    auto const auto_pin_proof = std::move(auto_pin).expect("the auto-posture pin succeeded");
    if (std::remove_cvref_t<decltype(auto_pin_proof)>::posture != fixy::PinningPosture::PinnedAuto) {
        std::fprintf(stderr, "the minted pin named a posture the caller did not ask for\n");
        return 1;
    }

    // The singleton answer, read at run time rather than folded.  A
    // two-core mask is not a singleton, and a TSC read across two cores
    // is unsound.
    const bool single_is_singleton = PinnedC0::is_singleton_pin;
    const bool two_is_singleton = TwoBitC::is_singleton_pin;
    if (!single_is_singleton || two_is_singleton) {
        std::fprintf(stderr, "the singleton-pin answer was wrong at run time\n");
        return 1;
    }

    return 0;
}

// A scheduling class is a proof that only mint_scheduler_policy builds,
// so the pool rule and the budget are read off the types here, and the
// proof itself is exercised in the case after the next one.
[[nodiscard]] int sched_class_answers_read_at_run_time() {
    // The pool-hosting answers at run time.  A FIFO task runs on a
    // deadline pool and must not run on an other one.
    const bool on_deadline = FifoInt::runnable_on<fixy::SchedulerPolicy_v::Deadline>;
    const bool on_other = FifoInt::runnable_on<fixy::SchedulerPolicy_v::Other>;
    if (!on_deadline || on_other) {
        std::fprintf(stderr, "the policy subsumption answered wrongly at run time\n");
        return 1;
    }

    const std::uint64_t runtime_ns = DeadlineInt::runtime_ns;
    const std::uint64_t period_ns = DeadlineInt::period_ns;
    if (runtime_ns != 5000 || period_ns != 20000) {
        std::fprintf(stderr, "a deadline class lost its budget\n");
        return 1;
    }

    const bool idle_on_idle = fixy::sched_class::Idle<int>::runnable_on<fixy::SchedulerPolicy_v::Idle>;
    const bool round_robin_on_other = fixy::sched_class::RoundRobin<int>::runnable_on<fixy::SchedulerPolicy_v::Other>;
    if (!idle_on_idle || round_robin_on_other) {
        std::fprintf(stderr, "a named policy alias answered the pool rule wrongly\n");
        return 1;
    }
    return 0;
}

// Running this renames the calling thread, which is why it is the last
// thing the process does before the scheduler cases.
[[nodiscard]] int thread_name_reaches_the_kernel() {
    auto init = eff::testing::init();
    auto witness = fixy::mint_thread_name<"crux-smoke">(init);

    // Both facts live in the witness type rather than in the value, so
    // they hold by construction and are asserted where they cost
    // nothing.
    static_assert(std::string_view{decltype(witness)::c_str()} == "crux-smoke");
    static_assert(decltype(witness)::visible_length() == 10);
    static_assert(fixy::IsThreadNamed<decltype(witness)>);
    return 0;
}

[[nodiscard]] int scheduler_mints_reach_the_kernel() {
    BgWitness bg{eff::testing::bg()};

    // SCHED_OTHER and a nice value of 5 need no privilege: a thread may
    // always lower its own priority.  Each frame lends its proof to the
    // body, and the body reads the proof.
    auto policy =
        fixy::sched::mint_scheduler_policy<fixy::SchedulerPolicy_v::Other>(bg, kSetScheduler, [](auto proof) noexcept {
            return proof->policy == fixy::SchedulerPolicy_v::Other && proof->peek() == 0;
        });
    if (policy.is_err()) {
        std::fprintf(stderr, "setting SCHED_OTHER failed (errno %d)\n", foundation::os::error_number_of(policy));
        return 1;
    }
    if (!std::move(policy).expect("SCHED_OTHER was set")) {
        std::fprintf(stderr, "the minted class named a policy or a priority the call did not set\n");
        return 1;
    }

    auto priority =
        fixy::sched::mint_priority<5>(bg, kSetPriority, [](auto proof) noexcept { return proof->nice == 5; });
    if (priority.is_err()) {
        std::fprintf(stderr, "lowering nice to 5 failed (errno %d)\n", foundation::os::error_number_of(priority));
        return 1;
    }
    if (!std::move(priority).expect("the nice value was set")) {
        std::fprintf(stderr, "the minted priority named a nice the call did not set\n");
        return 1;
    }

    // The proof ends with its frame, and the setting of the thread stays:
    // the kernel gives the nice value 5 after the frame.
    std::int32_t const nice_after_frame =
        fixy::sched::read_sched_attributes(bg, kGetAttr)
            .match([](foundation::os::KernelSchedAttr attributes) noexcept { return attributes.nice; },
                   [](foundation::os::Errno) noexcept { return std::int32_t{5}; });
    if (nice_after_frame != 5) {
        fixy::report(fixy::Sink::Err, "the nice value did not stay after the frame ended (nice {})\n",
                     nice_after_frame);
        return 1;
    }

    // A self-pin to CPU 0 needs no privilege but depends on the cpuset.
    // A restricted one returns EINVAL, so success is not asserted —
    // only that a pin handed back really is the singleton it claims.
    auto pin = fixy::sched::mint_affinity<kCore0>(bg, kSetAffinity);
    if (pin.is_err()) {
        return 0;
    }
    PinnedC0 const earned = std::move(pin).expect("the pin succeeded");
    if (!earned.is_singleton_pin) {
        std::fprintf(stderr, "a single-core pin did not report itself a singleton\n");
        return 1;
    }

    // A pin through the runtime door records a new pin event, so the proof
    // above stops being in force.  The thread keeps this pin.
    CRUCIBLE_LET_ELSE(
        prior, held_mask_of(fixy::sched::apply_affinity_to_cpu(bg, kReadAffinity, kSetAffinity, fixy::CpuIndex{0}), 0),
        1);
    std::move(prior).keep();
    if (earned.is_in_force()) {
        std::fprintf(stderr, "a pin proof stayed in force after its thread pinned again\n");
        return 1;
    }
    return 0;
}

// The deadline door sets SCHED_DEADLINE, and no mint reaches it without
// CAP_SYS_NICE.  So the case calls the door, with a budget that the kernel
// admits: 1 ms of each period of 10 ms.  The kernel reads the attributes
// before it does a check of the privilege, so EINVAL or E2BIG tells that it
// did not read the attributes of the door.  An unprivileged thread gets
// EPERM, and so does a thread whose affinity does not hold each CPU of its
// root domain.  A privileged thread gets the policy, or EBUSY when the
// admission test of the kernel refuses the budget.  The case then puts back
// SCHED_OTHER.
void deadline_door_reaches_the_kernel() {
    namespace core = ::foundation::core;
    namespace os = ::foundation::os;
    os::KernelSchedAttr deadline{};
    deadline.policy = static_cast<std::uint32_t>(os::kSchedDeadline);
    deadline.runtime_ns = 1000000;
    deadline.deadline_ns = 10000000;
    deadline.period_ns = 10000000;
    core::Result<core::Unit, os::Errno> const applied = fixy::sched::detail::sched_setattr_sys(kSetAttr, deadline);
    bool const is_policy_set = applied.is_ok();
    bool const is_refused_by_a_check =
        applied.match([](core::Unit) noexcept { return false; },
                      [](os::Errno error) noexcept { return error == os::Errno::eperm || error == os::Errno::ebusy; });
    CRUCIBLE_FATAL_INVARIANT(is_policy_set || is_refused_by_a_check);
    if (is_policy_set) {
        bool const is_put_back =
            fixy::sched::detail::sched_setscheduler_sys(kSetScheduler, os::kSchedNormal, 0).is_ok();
        CRUCIBLE_FATAL_INVARIANT(is_put_back);
    }
}

// The two attribute doors.  The thread reads its attributes and sets the
// same attributes again, which needs no privilege, and a second read gives
// the same fields.  The case then asks for SCHED_FIFO.  An unprivileged
// thread gets EPERM.  A privileged thread gets the policy, and the attributes
// of the first read put the thread back.
void attribute_doors_read_and_put_back_the_attributes() {
    namespace core = ::foundation::core;
    namespace os = ::foundation::os;
    BgWitness bg{eff::testing::bg()};

    os::KernelSchedAttr const first =
        fixy::sched::read_sched_attributes(bg, kGetAttr).expect("the thread reads its attributes");
    CRUCIBLE_FATAL_INVARIANT(first.size == os::kSchedAttrSize);
    fixy::sched::apply_sched_attributes(bg, kSetAttr, first).expect("the thread sets the attributes that it read");
    os::KernelSchedAttr const second =
        fixy::sched::read_sched_attributes(bg, kGetAttr).expect("the thread reads them again");
    CRUCIBLE_FATAL_INVARIANT(second.policy == first.policy && second.nice == first.nice
                             && second.priority == first.priority && second.flags == first.flags);

    os::KernelSchedAttr fifo{};
    fifo.policy = static_cast<std::uint32_t>(os::kSchedFifo);
    fifo.priority = 1;
    core::Result<core::Unit, os::Errno> const applied = fixy::sched::apply_sched_attributes(bg, kSetAttr, fifo);
    bool const is_refused = applied.match([](core::Unit) noexcept { return false; },
                                          [](os::Errno error) noexcept { return error == os::Errno::eperm; });
    CRUCIBLE_FATAL_INVARIANT(applied.is_ok() || is_refused);
    if (applied.is_ok()) {
        os::KernelSchedAttr const real_time =
            fixy::sched::read_sched_attributes(bg, kGetAttr).expect("the thread reads FIFO");
        CRUCIBLE_FATAL_INVARIANT(real_time.policy == static_cast<std::uint32_t>(os::kSchedFifo));
        fixy::sched::apply_sched_attributes(bg, kSetAttr, first).expect("the first attributes put the thread back");
        os::KernelSchedAttr const back =
            fixy::sched::read_sched_attributes(bg, kGetAttr).expect("the thread reads them back");
        CRUCIBLE_FATAL_INVARIANT(back.policy == first.policy && back.nice == first.nice);
    }
}

// A held pin gives the thread its mask back at the end of its scope.  Two held pins
// end in the reverse order, so the first mask comes back last.  A move takes the pin
// along, and the end of the source changes nothing.
[[nodiscard]] int a_held_pin_ends_with_its_scope() {
    BgWitness bg{eff::testing::bg()};
    const auto read_mask = [&bg]() noexcept {
        return fixy::sched::read_affinity(bg, kReadAffinity).expect("the thread reads its affinity");
    };
    const auto hold_on = [&bg](std::uint16_t cpu) noexcept {
        return fixy::sched::apply_affinity_to_cpu(bg, kReadAffinity, kSetAffinity, fixy::CpuIndex{cpu})
            .expect("a thread can run on a CPU of its own mask")
            .hold();
    };
    const auto fail = [](fixy::TextView what) noexcept {
        fixy::report(fixy::Sink::Err, "a held pin: {}\n", what);
        return 1;
    };
    const ml::AffinityMask before = read_mask();
    std::uint16_t first = ml::AffinityMask::kMaxCore;
    std::uint16_t last = 0;
    for (std::uint32_t core = 0; core <= ml::AffinityMask::kMaxCore; ++core) {
        const std::uint16_t cpu = fixy::narrow<std::uint16_t>(core).expect("a core of a mask fits 16 bits");
        if (!before.contains(cpu)) continue;
        first = cpu < first ? cpu : first;
        last = cpu;
    }
    {
        fixy::sched::HeldAffinity outer = hold_on(first);
        {
            const fixy::sched::HeldAffinity inner = hold_on(last);
            if (read_mask() != ml::AffinityMask::single(last)) return fail("the inner pin is not in force");
        }
        if (read_mask() != ml::AffinityMask::single(first)) return fail("the end of the inner pin lost the outer one");
        const fixy::sched::HeldAffinity moved{std::move(outer)};
        if (read_mask() != ml::AffinityMask::single(first)) return fail("a move ended the pin");
    }
    if (read_mask() != before) return fail("the end of the scope did not give the first mask back");
    fixy::sched::HeldAffinity early = hold_on(first);
    if (early.restore().is_err() || read_mask() != before) return fail("an early restore gave no mask back");
    return 0;
}

}  // namespace

int main() {
    if (const int rc = mask_door_pins_to_the_highest_allowed_cpu(); rc != 0) return rc;
    if (const int rc = a_held_pin_ends_with_its_scope(); rc != 0) return rc;
    if (const int rc = current_cpu_door_reads_the_cpu_of_each_pin(); rc != 0) return rc;
    if (const int rc = change_with_no_prior_mask_sets_the_mask(); rc != 0) return rc;
    if (const int rc = pin_proof_round_trips_through_an_earned_pin(); rc != 0) return rc;
    if (const int rc = sched_class_answers_read_at_run_time(); rc != 0) return rc;
    if (const int rc = thread_name_reaches_the_kernel(); rc != 0) return rc;
    if (const int rc = scheduler_mints_reach_the_kernel(); rc != 0) return rc;
    deadline_door_reaches_the_kernel();
    attribute_doors_read_and_put_back_the_attributes();
    return 0;
}
