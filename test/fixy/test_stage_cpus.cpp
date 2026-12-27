// Tests of the CPUs of the stages of fixy/concurrent/StageCpus.h, and of the
// pins of two threaded pipeline runs at the same time.
//
// The plans read a planted sysfs tree of eight CPUs in two cache clusters,
// cpu0 to cpu3 and cpu4 to cpu7, and each plan claims in a table of its own.
// The threaded tests run on the host, after the load of its host facts, and
// claim in the table of the process: one on the mask of the caller, and one on a
// narrower mask.  Each stage takes the mask of the CPUs near its CPU, such as its
// L3 group, or pins to one CPU when the test runs on isolated CPUs.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/concurrent/StageCpus.h>
#include <fixy/os/Futex.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Topology.h>

#include <foundation/Platform.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Index.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../door_keys.h"

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::foundation::algebra::lattices::AffinityLattice;
using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::core::Atomic;
using ::foundation::core::FixedArray;
using ::foundation::core::Index;
using ::fixy::topology::Topology;

[[nodiscard]] Topology planted_topology() noexcept {
    const eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>
        test_ctx{eff::testing::test()};
    return Topology::probe_tree(test_ctx, STAGE_CPUS_SYSFS_ROOT);
}

// The mask of the CPUs of a list.
template <std::size_t Count>
[[nodiscard]] AffinityMask mask_of(FixedArray<std::uint16_t, Count> const& cpus) noexcept {
    AffinityMask mask{};
    for (std::uint16_t const cpu : cpus) {
        mask = AffinityLattice::join(mask, AffinityMask::single(cpu));
    }
    return mask;
}

// The CPU of a stage that a plan pins, and the slot of a stage that runs
// unpinned.
[[nodiscard]] constexpr cc::StageCpu pinned_to(std::uint32_t cpu) noexcept {
    return cc::StageCpu::some(::fixy::CpuIndex{cpu});
}
constexpr cc::StageCpu unpinned{};

// The CPU of a slot for a report, or -1 for a stage with no CPU.
[[nodiscard]] long long reported_cpu(cc::StageCpu const& cpu) noexcept {
    for (::fixy::CpuIndex const held : cpu) {
        return held.raw();
    }
    return -1;
}

// Zero when the plan is the expected plan.  Else it reports each stage that
// differs and gives one.
template <std::size_t Stages>
[[nodiscard]] int expect_plan(::fixy::TextView what, ::fixy::View<cc::StageCpu const, Stages> got,
                              FixedArray<cc::StageCpu, Stages> const& want) noexcept {
    int failures = 0;
    for (Index<Stages> const stage : FixedArray<cc::StageCpu, Stages>::indices()) {
        if (got.at(stage) == want.at(stage)) continue;
        ::fixy::report(::fixy::Sink::Err, "{}: stage {} got CPU {}, want CPU {}\n", what, stage.raw(),
                       reported_cpu(got.at(stage)), reported_cpu(want.at(stage)));
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}

// Zero when no CPU is in the two plans.
[[nodiscard]] int expect_disjoint(::fixy::TextView what, ::fixy::View<cc::StageCpu const> first,
                                  ::fixy::View<cc::StageCpu const> second) noexcept {
    for (cc::StageCpu const& left : first) {
        for (::fixy::CpuIndex const held : left) {
            for (cc::StageCpu const& right : second) {
                if (right != cc::StageCpu::some(held)) continue;
                ::fixy::report(::fixy::Sink::Err, "{}: two stages of two live runs hold CPU {}\n", what, held.raw());
                return 1;
            }
        }
    }
    return 0;
}

// More stages than one cluster: the extra stages take the next cluster.
[[nodiscard]] int six_stages_take_the_next_cluster() noexcept {
    Topology const topology = planted_topology();
    cc::CpuClaims claims{};
    cc::StageCpuClaim<6> const plan =
        cc::claim_stage_cpus<6>(claims, AffinityMask::range(0, 7), topology.cache_clusters(), AffinityMask{});
    return expect_plan("six stages on two clusters of four CPUs", plan.cpus(),
                       FixedArray<cc::StageCpu, 6>{pinned_to(0), pinned_to(1), pinned_to(2), pinned_to(3), pinned_to(4),
                                                   pinned_to(5)});
}

// More stages than CPUs: each CPU takes one stage, and each other stage runs
// unpinned.
[[nodiscard]] int stages_past_the_mask_run_unpinned() noexcept {
    Topology const topology = planted_topology();
    cc::CpuClaims claims{};
    cc::StageCpuClaim<10> const plan =
        cc::claim_stage_cpus<10>(claims, AffinityMask::range(0, 7), topology.cache_clusters(), AffinityMask{});
    return expect_plan("ten stages on eight CPUs", plan.cpus(),
                       FixedArray<cc::StageCpu, 10>{pinned_to(0), pinned_to(1), pinned_to(2), pinned_to(3),
                                                    pinned_to(4), pinned_to(5), pinned_to(6), pinned_to(7), unpinned,
                                                    unpinned});
}

// Two runs at the same time: the second run takes no CPU that the first run
// holds.  After the first run gives its CPUs back, a third run takes them.
[[nodiscard]] int two_live_runs_share_no_cpu() noexcept {
    Topology const topology = planted_topology();
    cc::CpuClaims claims{};
    cc::StageCpuClaim<3> first =
        cc::claim_stage_cpus<3>(claims, AffinityMask::range(0, 7), topology.cache_clusters(), AffinityMask{});
    cc::StageCpuClaim<3> second =
        cc::claim_stage_cpus<3>(claims, AffinityMask::range(0, 7), topology.cache_clusters(), AffinityMask{});
    int failures = expect_disjoint("two runs of three stages at the same time", first.cpus(), second.cpus());
    failures += expect_plan("the first run", first.cpus(),
                            FixedArray<cc::StageCpu, 3>{pinned_to(0), pinned_to(1), pinned_to(2)});
    failures += expect_plan("the second run", second.cpus(),
                            FixedArray<cc::StageCpu, 3>{pinned_to(3), pinned_to(4), pinned_to(5)});

    cc::give_back_stage_cpus(std::move(first));
    cc::StageCpuClaim<3> third =
        cc::claim_stage_cpus<3>(claims, AffinityMask::range(0, 7), topology.cache_clusters(), AffinityMask{});
    failures += expect_plan("a run after the first run gave its CPUs back", third.cpus(),
                            FixedArray<cc::StageCpu, 3>{pinned_to(0), pinned_to(1), pinned_to(2)});
    cc::give_back_stage_cpus(std::move(second));
    cc::give_back_stage_cpus(std::move(third));
    for (std::uint32_t cpu = 0; cpu < 8; ++cpu) {
        if (!claims.is_claimed(::fixy::CpuIndex{cpu})) continue;
        ::fixy::report(::fixy::Sink::Err, "CPU {} stays claimed after each run gave its CPUs back\n", cpu);
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}

// One stage gives its CPU back alone, and the end of the claim gives back
// each other CPU of the run.
[[nodiscard]] int one_stage_gives_its_cpu_back() noexcept {
    Topology const topology = planted_topology();
    cc::CpuClaims claims{};
    int failures = 0;
    {
        cc::StageCpuClaim<2> plan =
            cc::claim_stage_cpus<2>(claims, AffinityMask::range(0, 7), topology.cache_clusters(), AffinityMask{});
        plan.give_back(::foundation::core::index<0>());
        failures += expect_plan("a run after its first stage gave its CPU back", plan.cpus(),
                                FixedArray<cc::StageCpu, 2>{unpinned, pinned_to(1)});
        failures += claims.is_claimed(::fixy::CpuIndex{0}) ? 1 : 0;
        failures += claims.is_claimed(::fixy::CpuIndex{1}) ? 0 : 1;
    }
    failures += claims.is_claimed(::fixy::CpuIndex{1}) ? 1 : 0;
    // A CPU past the last core of a mask is in no claim.
    failures += claims.is_claimed(::fixy::CpuIndex{AffinityMask::kEndCore}) ? 1 : 0;
    return failures == 0 ? 0 : 1;
}

// The cluster with the most CPUs of the mask comes first, and only CPUs of
// the mask are candidates.  An empty mask pins no stage.
[[nodiscard]] int the_mask_orders_the_clusters() noexcept {
    Topology const topology = planted_topology();
    cc::CpuClaims claims{};
    cc::StageCpuClaim<4> plan = cc::claim_stage_cpus<4>(claims, mask_of(FixedArray<std::uint16_t, 4>{1, 4, 5, 6}),
                                                        topology.cache_clusters(), AffinityMask{});
    int failures = expect_plan("a mask with three CPUs of the second cluster", plan.cpus(),
                               FixedArray<cc::StageCpu, 4>{pinned_to(4), pinned_to(5), pinned_to(6), pinned_to(1)});
    cc::give_back_stage_cpus(std::move(plan));

    cc::StageCpuClaim<2> const empty_plan =
        cc::claim_stage_cpus<2>(claims, AffinityMask{}, topology.cache_clusters(), AffinityMask{});
    failures += expect_plan("an empty mask", empty_plan.cpus(), FixedArray<cc::StageCpu, 2>{unpinned, unpinned});
    return failures == 0 ? 0 : 1;
}

// ── Two threaded runs at the same time, on the host ──────────────────────

constexpr std::size_t KiB = 1024;
constexpr std::size_t kStagesOfRun = 12;
constexpr std::size_t kStagesOfTwoRuns = 2 * kStagesOfRun;

// The stages chain, so each handle names one channel.  The working set is
// past each private cache, so the pipeline starts one thread for each stage.
struct PinChannel {};

struct PinConsumer {
    using channel_type = PinChannel;
    static constexpr std::size_t per_call_working_set = 64 * 1024 * KiB;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] ::fixy::Option<int> try_pop() noexcept { return ::fixy::Option<int>::some(1); }
};

struct PinProducer {
    using channel_type = PinChannel;
    static constexpr std::size_t per_call_working_set = 64 * 1024 * KiB;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
};

// The count of the stage bodies that started, and the mask of the thread of
// each one after its pin.  A stage pinned to a reserved CPU has a mask of one
// CPU, and a stage on a shared host has the mask of the CPUs near it.  A stage
// with no CPU keeps the mask of the caller.
Atomic<std::uint32_t> stage_arrivals{0};
::fixy::futex::FutexWord stage_gate{0};
FixedArray<AffinityMask, kStagesOfTwoRuns> stage_masks{};

// Each body waits until each stage of the two runs started, so the claims of
// the two runs live at the same time.  Then it reads the mask of its thread.
// The last stage opens the gate and wakes the others.  The others sleep on
// the futex word of the gate and do not spin, because many threads that spin
// on one word can starve the threads that still have to arrive.
void pinned_stage(PinConsumer&&, PinProducer&&) noexcept {
    const eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block, eff::Effect::Nondet>> waiter{
        eff::testing::bg()};
    std::uint32_t const arrival = stage_arrivals.fetch_add_acq_rel(1);
    if (arrival + 1 == kStagesOfTwoRuns) {
        stage_gate.store_release(1);
        static_cast<void>(::fixy::futex::wake_all(waiter, stage_gate).expect("the kernel wakes the waiting stages"));
    }
    while (stage_gate.load_acquire() == 0) {
        static_cast<void>(::fixy::futex::wait(waiter, stage_gate, 0).expect("a stage waits on the word of the gate"));
    }
    const ::fixy::BgDrainCtx bg{eff::testing::bg()};
    AffinityMask const mask =
        ::fixy::sched::read_affinity(bg, crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>)
            .expect("a thread reads its own affinity mask");
    // Each stage has its own arrival, so no other thread writes this element at the same time.
    stage_masks.set(Index<kStagesOfTwoRuns>::check(arrival).expect("each stage arrives one time"), mask);
}

// One run of twelve pinned stages.
struct PipelineRun {
    void operator()() noexcept {
        const ::fixy::BgDrainCtx bg{eff::testing::bg()};
        auto const stage = [&bg]() noexcept { return cc::mint_stage<&pinned_stage>(bg, PinConsumer{}, PinProducer{}); };
        auto pipeline = cc::mint_pipeline(bg, stage(), stage(), stage(), stage(), stage(), stage(), stage(), stage(),
                                          stage(), stage(), stage(), stage());
        CRUCIBLE_FATAL_INVARIANT(std::move(pipeline).run(bg).is_ok());
    }
};

// Runs two pipelines of twelve stages at the same time on the mask of the
// calling thread, which the two threads of the runs take.
void run_two_pipelines() noexcept {
    const ::fixy::BgDrainCtx bg{eff::testing::bg()};
    stage_arrivals.store_release(0);
    stage_gate.store_release(0);
    PipelineRun first{};
    PipelineRun second{};
    ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(first), std::move(second))
        .expect("the test starts the two threads that run the two pipelines");
}

// The topology that the load of the host facts keeps, which the placement of
// the stages reads.
[[nodiscard]] ::fixy::topology::Topology const& host_topology() noexcept {
    const ::fixy::InitLoadCtx startup{eff::testing::init()};
    return *cc::ParallelismRule::load_host_topology(startup);
}

// The mask of the calling thread.
[[nodiscard]] AffinityMask read_own_mask() noexcept {
    const ::fixy::BgDrainCtx bg{eff::testing::bg()};
    return ::fixy::sched::read_affinity(bg, crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>)
        .expect("the test reads its own affinity mask");
}

// The stages of two runs on reserved CPUs: no two pinned stages share a CPU, and
// each reserved core takes a stage.  The cache clusters of a host can hold fewer
// than twenty-four CPUs each, so a plan that reads only one cluster pins two
// stages to one CPU.  Fewer free cores than stages leave some stages unpinned.
[[nodiscard]] int expect_a_cpu_of_its_own_for_each_stage(AffinityMask const& reserved) noexcept {
    ::fixy::topology::Topology const& host = host_topology();
    int failures = 0;
    std::size_t pinned = 0;
    for (Index<kStagesOfTwoRuns> const left : FixedArray<AffinityMask, kStagesOfTwoRuns>::indices()) {
        AffinityMask const& left_mask = stage_masks.at(left);
        if (left_mask.popcount() != 1) continue;
        ++pinned;
        for (Index<kStagesOfTwoRuns> const right : FixedArray<AffinityMask, kStagesOfTwoRuns>::indices()) {
            if (right.raw() <= left.raw() || !(stage_masks.at(right) == left_mask)) continue;
            ::fixy::report(::fixy::Sink::Err, "two threaded runs at the same time pinned stages {} and {} to one CPU\n",
                           left.raw(), right.raw());
            ++failures;
        }
    }
    std::size_t const cores = ::fixy::topology::one_cpu_of_each_trusted_core(host, cc::ParallelismRule::host_trust(),
                                                                             reserved, AffinityMask{})
                                  .popcount();
    std::size_t const expected = ::fixy::min(cores, kStagesOfTwoRuns);
    if (pinned != expected) {
        ::fixy::report(::fixy::Sink::Err, "{} of {} stages got a CPU of {} reserved cores, want {}\n", pinned,
                       kStagesOfTwoRuns, cores, expected);
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}

// The stages of two runs on CPUs that other processes can share: each stage keeps
// the CPUs of the node of its CPU (node_cpus_of of fixy/os/MachineModel.h),
// and not one CPU.  So the stages of two processes do not pile onto the same
// CPUs.  A stage reports its mask and not its CPU, so the mask must be the one of
// a CPU that it holds.  A caller with fewer cores than stages leaves some stages
// with no CPU, and they keep its mask.
[[nodiscard]] int expect_the_node_of_each_stage(AffinityMask const& caller) noexcept {
    ::fixy::topology::Topology const& host = host_topology();
    ::fixy::topology::HostTrust const trust = cc::ParallelismRule::host_trust();
    std::size_t const cores =
        ::fixy::topology::one_cpu_of_each_trusted_core(host, trust, caller, AffinityMask{}).popcount();
    int failures = 0;
    for (Index<kStagesOfTwoRuns> const stage : FixedArray<AffinityMask, kStagesOfTwoRuns>::indices()) {
        AffinityMask const& mask = stage_masks.at(stage);
        bool is_expected = cores < kStagesOfTwoRuns && mask == caller;
        for (::fixy::CpuIndex const cpu : mask) {
            cc::StageMasks const masks{.begin = ::fixy::topology::nearby_cpus_of(host, trust, cpu, caller),
                                       .beside =
                                           cc::NodeCpus{::fixy::topology::node_cpus_of(host, trust, cpu, caller)}};
            is_expected = is_expected || mask == masks.keep();
        }
        if (is_expected && (mask.popcount() > 1 || caller.popcount() == 1)) continue;
        ::fixy::report(::fixy::Sink::Err,
                       "stage {} of a run on shared CPUs has a mask of {} CPUs, not the node of one of them\n",
                       stage.raw(), mask.popcount());
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}

// Two runs of twelve stages at the same time on the mask of the calling thread:
// each stage pins to one CPU on isolated CPUs, such as the cores of a claim of
// loop bench, and else it keeps the node of its CPU.  Each CPU is free again
// after the two runs.
[[nodiscard]] int two_runs_place_each_stage() noexcept {
    AffinityMask const caller = read_own_mask();
    AffinityMask const reserved = ::fixy::topology::reserved_cpus_of(host_topology(), caller);
    run_two_pipelines();
    int failures =
        reserved.is_empty() ? expect_the_node_of_each_stage(caller) : expect_a_cpu_of_its_own_for_each_stage(reserved);
    for (std::uint32_t cpu = 0; cpu <= AffinityMask::kMaxCore; ++cpu) {
        if (!cc::process_cpu_claims()->is_claimed(::fixy::CpuIndex{cpu})) continue;
        ::fixy::report(::fixy::Sink::Err, "CPU {} stays claimed after the two runs\n", cpu);
        ++failures;
        break;
    }
    return failures == 0 ? 0 : 1;
}

// The same two runs on a mask with the last CPU of the caller cut, as a taskset
// gives it.  The narrower mask changes no rule of the placement.
[[nodiscard]] int two_runs_on_a_narrower_mask_place_each_stage() noexcept {
    const ::fixy::BgDrainCtx bg{eff::testing::bg()};
    AffinityMask const caller = read_own_mask();
    if (caller.popcount() < 3) return 0;
    AffinityMask last{};
    for (::fixy::CpuIndex const cpu : caller) {
        last = ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(AffinityMask{});
    }
    ::fixy::sched::PriorAffinity prior =
        ::fixy::sched::apply_affinity_to_mask(bg,
                                              crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>,
                                              crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>,
                                              AffinityLattice::difference(caller, last))
            .expect("the test narrows its own affinity mask");
    int const failures = two_runs_place_each_stage();
    std::move(prior).restore().expect("the test restores its own affinity mask");
    return failures;
}

// The start of a stage thread takes the two masks of its pin: the thread ends with
// the kept mask, a pin on one CPU keeps that CPU, and a stage with no pin keeps the
// mask of its starter.  A refused first mask does not stop the second one.  Each
// mask that the kernel takes is one pin event of the thread, so the events show a
// first mask that the second one hides.  The
// test runs the start on its own thread and gives that thread its mask back.
[[nodiscard]] int a_stage_thread_keeps_the_second_mask() noexcept {
    const ::fixy::BgDrainCtx bg{eff::testing::bg()};
    auto const read_mask = [&bg]() noexcept {
        return ::fixy::sched::read_affinity(bg, crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>)
            .expect("the test reads its own affinity mask");
    };
    AffinityMask const caller = read_mask();
    AffinityMask one_cpu{};
    for (::fixy::CpuIndex const cpu : caller) {
        one_cpu = ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(one_cpu);
    }
    AffinityMask const not_online = AffinityLattice::difference(AffinityLattice::top(), host_topology().online_cpus());
    int failures = 0;
    constexpr auto kSetKey = crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>;
    auto const expect_kept = [&](::fixy::TextView what, cc::StagePin const& pin, std::uint64_t masks,
                                 AffinityMask const& want) noexcept {
        std::uint64_t const before = ::fixy::detail::pin_events.take();
        cc::take_stage_masks(bg, kSetKey, pin);
        std::uint64_t const taken = ::fixy::detail::pin_events.take() - before - 1;
        if (taken == masks && AffinityLattice::meet(read_mask(), caller) == want) return;
        ::fixy::report(::fixy::Sink::Err, "{} gave the thread {} masks, want {}, or it left another mask\n", what,
                       taken, masks);
        ++failures;
    };
    // On a mask of one CPU the second mask is equal to the first one, and the thread
    // takes one.
    std::uint64_t const masks_of_wider_pin = one_cpu == caller ? 1 : 2;
    cc::NodeCpus const each_cpu{caller};
    expect_kept("a stage with no pin", cc::StagePin{}, 0, caller);
    expect_kept("a pin on one CPU", cc::StagePin::some(cc::StageMasks{.begin = one_cpu}), 1, one_cpu);
    expect_kept("a pin with a wider second mask",
                cc::StagePin::some(cc::StageMasks{.begin = one_cpu, .beside = each_cpu}), masks_of_wider_pin, caller);
    if (!not_online.is_empty()) {
        expect_kept("a pin whose first mask the kernel refuses",
                    cc::StagePin::some(cc::StageMasks{.begin = not_online, .beside = each_cpu}), 1, caller);
    }
    static_cast<void>(::fixy::sched::change_affinity_to_mask(bg, kSetKey, caller));
    return failures == 0 ? 0 : 1;
}

// The count of the CPUs that the stages of an unpinnable run saw claimed.
Atomic<std::uint32_t> claims_seen_by_unpinned_stages{0};

// A stage under the foreground context cannot pin its thread, and its body states
// that.  It counts the claimed CPUs of the process while its run lives.
constexpr cc::keeps_cpus_of_starter kForegroundStage{"a foreground stage of this test sets no mask"};
[[= kForegroundStage]] void unpinned_stage(PinConsumer&&, PinProducer&&) noexcept {
    for (std::uint32_t cpu = 0; cpu <= AffinityMask::kMaxCore; ++cpu) {
        if (cc::process_cpu_claims()->is_claimed(::fixy::CpuIndex{cpu})) {
            static_cast<void>(claims_seen_by_unpinned_stages.fetch_add_acq_rel(1));
        }
    }
}

// A threaded run of stages that cannot pin holds no claim, so a run of
// pinned stages at the same time can take each CPU.
[[nodiscard]] int unpinnable_stages_hold_no_claim() noexcept {
    const ::fixy::HotFgCtx ctx = eff::testing::foreground();
    const ::fixy::BgDrainCtx coordinator{eff::testing::bg()};
    auto pipeline = cc::mint_pipeline(coordinator, cc::mint_stage<&unpinned_stage>(ctx, PinConsumer{}, PinProducer{}),
                                      cc::mint_stage<&unpinned_stage>(ctx, PinConsumer{}, PinProducer{}));
    CRUCIBLE_FATAL_INVARIANT(std::move(pipeline).run(coordinator).is_ok());
    if (std::uint32_t const seen = claims_seen_by_unpinned_stages.load_acquire(); seen != 0) {
        ::fixy::report(::fixy::Sink::Err, "the stages of a run that cannot pin saw {} claimed CPUs\n", seen);
        return 1;
    }
    return 0;
}

void placed_stage(PinConsumer&&, PinProducer&&) noexcept {}

// Two stages that keep the CPUs of their starter come before a stage with a place,
// on a mask of one CPU.  Only the last stage claims, so it gets the CPU, and each of
// the other two sees that one claim.
[[nodiscard]] int stages_with_no_place_leave_the_cpu_to_a_later_stage() noexcept {
    const ::fixy::HotFgCtx ctx = eff::testing::foreground();
    const ::fixy::BgDrainCtx coordinator{eff::testing::bg()};
    static_cast<void>(host_topology());
    AffinityMask one_cpu{};
    for (::fixy::CpuIndex const cpu :
         ::fixy::sched::read_affinity(coordinator,
                                      crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>)
             .expect("the test reads its own affinity mask")) {
        one_cpu = ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(one_cpu);
    }
    ::fixy::sched::PriorAffinity prior =
        ::fixy::sched::apply_affinity_to_mask(
            coordinator, crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>,
            crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>, one_cpu)
            .expect("the test narrows its own affinity mask");
    claims_seen_by_unpinned_stages.store_release(0);
    auto pipeline = cc::mint_pipeline(coordinator, cc::mint_stage<&unpinned_stage>(ctx, PinConsumer{}, PinProducer{}),
                                      cc::mint_stage<&unpinned_stage>(ctx, PinConsumer{}, PinProducer{}),
                                      cc::mint_stage<&placed_stage>(coordinator, PinConsumer{}, PinProducer{}));
    CRUCIBLE_FATAL_INVARIANT(std::move(pipeline).run(coordinator).is_ok());
    std::move(prior).restore().expect("the test restores its own affinity mask");
    if (std::uint32_t const seen = claims_seen_by_unpinned_stages.load_acquire(); seen != 2) {
        ::fixy::report(::fixy::Sink::Err, "two stages with no place saw {} claims of the stage after them, want 2\n",
                       seen);
        return 1;
    }
    return 0;
}

}  // namespace

int main() {
    int failures = 0;
    failures += six_stages_take_the_next_cluster();
    failures += stages_past_the_mask_run_unpinned();
    failures += two_live_runs_share_no_cpu();
    failures += one_stage_gives_its_cpu_back();
    failures += the_mask_orders_the_clusters();
    failures += two_runs_place_each_stage();
    failures += two_runs_on_a_narrower_mask_place_each_stage();
    failures += a_stage_thread_keeps_the_second_mask();
    failures += unpinnable_stages_hold_no_claim();
    failures += stages_with_no_place_leave_the_cpu_to_a_later_stage();
    return failures == 0 ? 0 : 1;
}
