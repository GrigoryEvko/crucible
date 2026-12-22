#pragma once

// The places of the workers of a pool, from the topology of the host: one
// worker on each core, the workers of one L3 group next to each other, and
// the order in which each worker steals, near first.
//
//   auto plan = WorkerPlan<Max>::of_host(alloc, topology, trust, allowed, WorkerCount{n}, CallerPlace::none);
//   plan.places()                    // the places that SleepRoster reads
//   plan.cpu_of(worker)              // the CPU of the pin of a worker
//   plan.visit_victims(thief, visit) // the steal order of a thief
//
// Choice of the CPUs
//   The plan takes the CPUs of the allowed mask that the probe saw online, one
//   CPU of each core whose trust holds the SMT level of the host
//   (one_cpu_of_each_trusted_core of fixy/os/MachineModel.h).  So two workers
//   that spin never share the two SMT siblings of one core.  A core whose
//   trust holds no SMT level, such as a core of a guest whose measured pairs
//   share no core, gives each of its CPUs.  ParallelismRule::host_trust gives
//   the trust of the host.  The cores take the order of the steal order of fixy/os/Topology.h: package,
//   then the coarse and the fine middle level, then the core.  The plan takes
//   the first count cores of that order, so a pool of few workers fills one
//   L3 group before the next.  A host with fewer such cores than count gives a
//   plan of fewer workers.
//
// Places
//   Worker i takes position i of the order.  Its place names its L3 group and
//   its node as dense positions in the order of the workers.  So the workers
//   of a group, and of a node, are next to each other, as SleepRoster wants.
//   A host whose L3 groups and nodes cross (LevelOrder::LevelsCross) has no L3
//   level in the order, so the group of a worker is its node.
//
// Caller
//   CallerPlace::first_worker gives worker 0 a place and no CPU: worker 0 is
//   the thread of the caller, which keeps its own affinity.
//   CallerPlace::none gives each worker a CPU.
//
// Steal order
//   visit_victims walks the victims of a worker by the rings of its steal
//   order, as walk_steal_rings of fixy/os/Topology.h does: Sibling, the two
//   middle levels, Package and Remote, two rounds of each ring, each round
//   from the worker after the thief.  A retry answer keeps the thief on the
//   same victim for one more try.  A thief with no index, such as a caller
//   slot of a pool, walks each worker one time from worker 0, as the ring
//   Remote.  The pool walks its caller slots itself.
//
// Spread
//   spread() gives the seats of the workers in the order that spreads a call
//   over the dies of the host (fixy/concurrent/SpreadOrder.h).  A host with no
//   trusted die and no trusted L3 group has no seat, and a flat plan has none.
//   The pool then takes its members near first.
//
// First worker of a slot
//   first_worker_of_slot gives the worker where the map of the calls of a
//   caller slot starts (the map of fixy/concurrent/RangeCall.h).  It reads the
//   bits of the index of the slot in the reverse order, as a fraction of the
//   workers.  So the slots 0, 1, 2 and 3 start at 0, 1/2, 1/4 and 3/4 of the
//   workers.  A claim of a slot takes the lowest free one, so a few callers
//   hold the lowest slots.  Their first workers lie evenly over the workers
//   for each count of callers.
//
// Flat plan
//   flat(count) gives count workers in one group and one node, with no CPU
//   and one ring of all: the plan of a test, or of a host with no topology.
//
// Storage
//   A plan holds its arrays in place, with no allocation.  So a pool holds it
//   by value as a const part, and a copy shares nothing.  of_host allocates
//   only the two steal orders and the seats of its work, and frees them before
//   it returns.
//
// Claims
//   A pool that pins its workers first claims its cores in the table of
//   claimed CPUs of the process (claim_pool_cores below, and CpuClaims of
//   fixy/concurrent/StageCpus.h), and builds its plan from the CPUs of that
//   claim.  So the pool keeps off each core of a stage, of a thread that
//   spins, and of the isolated CPUs, and two pools share no core.
//
//     auto cores = claim_pool_cores(alloc, *process_cpu_claims(), topology, trust, allowed, WorkerCount{n});
//     auto plan = WorkerPlan<Max>::of_host(alloc, topology, trust, cores.cpus(), WorkerCount{n}, CallerPlace::none);

#include <fixy/Core.h>
#include <fixy/concurrent/SleepRoster.h>
#include <fixy/concurrent/SpreadOrder.h>
#include <fixy/concurrent/StageCpus.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/Topology.h>

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Id.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent {

struct WorkerCountTag final {};

// The count of the workers that a caller asks a plan for.
using WorkerCount = ::foundation::core::Id<WorkerCountTag, std::uint32_t>;

// The index of a caller slot of a pool (the first worker of a slot).
using CallerSlotId = ::foundation::core::Id<struct CallerSlotIdTag, std::uint32_t>;

// The worker of a pool of the count of workers where the map of a caller slot
// starts (the first worker of a slot).  Complexity: the 10 bits of an index.
[[nodiscard]] constexpr RosterWorker first_worker_of_slot(CallerSlotId slot, WorkerCount workers) noexcept {
    constexpr std::uint32_t kIndexBits = 10;
    CRUCIBLE_PRE(slot.raw() < 1u << kIndexBits && workers.raw() < 1u << kIndexBits);
    std::uint32_t reversed = 0;
    for (std::uint32_t bit = 0; bit < kIndexBits; ++bit)
        reversed = reversed << 1 | (slot.raw() >> bit & 1);
    return RosterWorker{reversed * workers.raw() >> kIndexBits};
}

// Whether worker 0 of a plan is the thread of the caller (the caller).
enum class CallerPlace : std::uint8_t {
    first_worker,
    none,
};

// A victim of a walk of a plan: a worker, and the ring of its distance from
// the thief.
struct VictimWorker {
    RosterWorker worker{0};
    ::fixy::topology::CpuDistance ring = ::fixy::topology::CpuDistance::Remote;
};

// The refusal of a plan: a topology whose probe refused its tree, or an
// allowed mask with no CPU that the probe saw online.
enum class PlanRefusal : std::uint8_t {
    CpuPastCapacity,
    NodePastCapacity,
    NoCpu,
};

template <std::size_t MaxWorkers>
    requires(MaxWorkers >= 1 && MaxWorkers <= 1023)
class WorkerPlan {
public:
    // The plan of at most count workers of the host (the choice of the CPUs
    // and the places), or its refusal.  count is at least 1 and at most
    // MaxWorkers.  The result is Result<WorkerPlan, PlanRefusal>, which the
    // body names, because the class is complete only there.  Complexity:
    // n log n in the CPUs of the mask, one time.
    [[nodiscard]] static auto of_host(::foundation::effects::cap::Alloc alloc,
                                      ::fixy::topology::Topology const& topology,
                                      ::fixy::topology::HostTrust const& trust,
                                      ::fixy::topology::AffinityMask const& allowed, WorkerCount count,
                                      CallerPlace caller) noexcept {
        using ::fixy::topology::Topology;
        using Answer = ::foundation::core::Result<WorkerPlan, PlanRefusal>;
        CRUCIBLE_PRE(count.raw() >= 1 && count.raw() <= MaxWorkers);
        if (topology.source() == Topology::Source::CpuPastCapacity) return Answer{err(PlanRefusal::CpuPastCapacity)};
        if (topology.source() == Topology::Source::NodePastCapacity) return Answer{err(PlanRefusal::NodePastCapacity)};
        ::fixy::topology::AffinityMask const cores =
            ::fixy::topology::one_cpu_of_each_trusted_core(topology, trust, allowed, ::fixy::topology::AffinityMask{});
        if (cores.is_empty()) return Answer{err(PlanRefusal::NoCpu)};
        ::fixy::topology::AffinityMask const chosen = first_cores_(alloc, topology, cores, count);
        ::fixy::topology::StealOrder const order{alloc, topology, chosen};
        WorkerPlan plan{};
        plan.caller_ = caller;
        plan.names_ = order.ring_names();
        for (::fixy::topology::CpuIndex const cpu : order.workers()) {
            static_cast<void>(plan.cpus_.append(cpu).expect("the plan takes at most MaxWorkers cores"));
        }
        for (::fixy::topology::StealRings const& rings : order.rings()) {
            static_cast<void>(plan.rings_.append(rings).expect("the plan takes at most MaxWorkers cores"));
        }
        plan.fill_places_();
        HeapArray<SpreadSeat> const seats =
            build_spread_seats(alloc, topology, trust, plan.cpus_.view(), plan.places_.view());
        for (SpreadSeat const seat : seats.view())
            static_cast<void>(plan.spread_.append(seat).expect("a seat for each worker of the plan"));
        return Answer{plan};
    }

    // The plan of count workers in one group and one node, with no CPU (the
    // flat plan).  count is at least 1 and at most MaxWorkers.  Complexity:
    // linear in the workers.
    [[nodiscard]] static WorkerPlan flat(WorkerCount count) noexcept {
        CRUCIBLE_PRE(count.raw() >= 1 && count.raw() <= MaxWorkers);
        using ::fixy::topology::CpuDistance;
        WorkerPlan plan{};
        plan.names_ = ::fixy::topology::StealRingNames{CpuDistance::Sibling, CpuDistance::L3Group, CpuDistance::Node,
                                                       CpuDistance::Package, CpuDistance::Remote};
        Index<::fixy::topology::steal_ring_count> const all =
            Index<::fixy::topology::steal_ring_count>::check(::fixy::topology::steal_ring_count - 1)
                .expect("the ring of all workers");
        for (std::uint32_t worker = 0; worker < count.raw(); ++worker) {
            ::fixy::topology::StealRings rings{};
            for (Index<::fixy::topology::steal_ring_count> const ring : ::fixy::topology::StealRingNames::indices()) {
                rings.low.set(ring, wrapping_narrow<std::uint16_t>(worker));
                rings.high.set(ring, wrapping_narrow<std::uint16_t>(worker + 1));
            }
            rings.low.set(all, std::uint16_t{0});
            rings.high.set(all, wrapping_narrow<std::uint16_t>(count.raw()));
            static_cast<void>(plan.rings_.append(rings).expect("count is at most MaxWorkers"));
            static_cast<void>(plan.places_.append(WorkerPlace{}).expect("count is at most MaxWorkers"));
        }
        return plan;
    }

    // The count of the workers.
    [[nodiscard]] std::size_t count() const noexcept { return places_.size(); }

    // The place of each worker, in the order of the workers (the places).
    [[nodiscard]] View<WorkerPlace const> places() const& noexcept { return places_.view(); }
    void places() const&& = delete("the View names the storage of a temporary plan");

    // The seats of the workers in the order that spreads a call over the dies of
    // the host, or no seat (the spread).
    [[nodiscard]] View<SpreadSeat const> spread() const& noexcept { return spread_.view(); }
    void spread() const&& = delete("the View names the storage of a temporary plan");

    // The CPU of the pin of the worker, or no value for a worker of a flat
    // plan, for worker 0 of a plan of CallerPlace::first_worker, and for an
    // index past the workers.
    [[nodiscard]] Option<::fixy::topology::CpuIndex> cpu_of(RosterWorker worker) const noexcept {
        if (caller_ == CallerPlace::first_worker && worker.raw() == 0) return none;
        for (auto const& held : cpus_.view().get(worker.raw())) {
            return Option<::fixy::topology::CpuIndex>::some(*held);
        }
        return none;
    }

    // Calls visit(VictimWorker) for each victim of the thief, near first,
    // until visit gives StealStep::stop (the steal order).  A thief with no
    // value, or with an index past the workers, walks each worker one time.
    // Complexity: linear in the workers, with no allocation.
    template <class Visit>
    void visit_victims(Option<RosterWorker> thief, Visit&& visit) const noexcept {
        for (RosterWorker const own : thief) {
            if (own.raw() >= count()) break;
            ::fixy::topology::walk_steal_rings(
                rings_.view(), names_, own.raw(), [&visit](::fixy::topology::RingVictim victim) noexcept {
                    return ::foundation::linear::call_lent(
                        visit, VictimWorker{.worker = RosterWorker{victim.position}, .ring = victim.ring});
                });
            return;
        }
        for (std::uint32_t worker = 0; worker < count(); ++worker) {
            VictimWorker const victim{.worker = RosterWorker{worker}, .ring = ::fixy::topology::CpuDistance::Remote};
            ::fixy::topology::StealStep answer = ::foundation::linear::call_lent(visit, victim);
            if (answer == ::fixy::topology::StealStep::retry) answer = ::foundation::linear::call_lent(visit, victim);
            if (answer == ::fixy::topology::StealStep::stop) return;
        }
    }

private:
    // A plan of no worker, which only the two doors above fill.
    constexpr WorkerPlan() noexcept = default;

    // The first count CPUs of the steal order of the cores (the choice of the
    // CPUs).  Complexity: n log n in the cores.
    [[nodiscard]] static ::fixy::topology::AffinityMask first_cores_(::foundation::effects::cap::Alloc alloc,
                                                                     ::fixy::topology::Topology const& topology,
                                                                     ::fixy::topology::AffinityMask const& cores,
                                                                     WorkerCount count) noexcept {
        ::fixy::topology::StealOrder const order{alloc, topology, cores};
        ::fixy::topology::AffinityMask chosen{};
        std::uint32_t taken = 0;
        for (::fixy::topology::CpuIndex const cpu : order.workers()) {
            if (taken == count.raw()) break;
            chosen = ::foundation::algebra::lattices::AffinityLattice::join(
                chosen, ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(::fixy::topology::AffinityMask{}));
            ++taken;
        }
        return chosen;
    }

    // The position of the first ring of the names that names the distance,
    // of the two middle rings, or no value.
    [[nodiscard]] Option<Index<::fixy::topology::steal_ring_count>>
    middle_ring_of_(::fixy::topology::CpuDistance distance) const noexcept {
        for (std::size_t position = 1; position <= 2; ++position) {
            Index<::fixy::topology::steal_ring_count> const ring =
                Index<::fixy::topology::steal_ring_count>::check(position).expect("a middle ring");
            if (names_.at(ring) == distance) return Option<Index<::fixy::topology::steal_ring_count>>::some(ring);
        }
        return none;
    }

    // The place of each worker from its rings (the places): a new group at
    // the first worker of each range of the L3 ring, or of the node ring when
    // the order has no L3 ring, and a new node at the first worker of each
    // range of the node ring.  Complexity: linear in the workers.
    void fill_places_() noexcept {
        Index<::fixy::topology::steal_ring_count> const node_ring =
            middle_ring_of_(::fixy::topology::CpuDistance::Node).expect("each level order names a node ring");
        Index<::fixy::topology::steal_ring_count> const group_ring =
            middle_ring_of_(::fixy::topology::CpuDistance::L3Group).value_or(node_ring);
        std::uint16_t group = 0;
        std::uint16_t node = 0;
        std::size_t position = 0;
        for (::fixy::topology::StealRings const& rings : rings_.view()) {
            if (position > 0 && rings.low.at(group_ring) == position) ++group;
            if (position > 0 && rings.low.at(node_ring) == position) ++node;
            static_cast<void>(places_.append(WorkerPlace{.group = PlaceGroup{group}, .node = PlaceNode{node}})
                                  .expect("a place for each worker of the plan"));
            ++position;
        }
    }

    FixedList<WorkerPlace, MaxWorkers> places_{};
    FixedList<::fixy::topology::CpuIndex, MaxWorkers> cpus_{};
    FixedList<SpreadSeat, MaxWorkers> spread_{};
    FixedList<::fixy::topology::StealRings, MaxWorkers> rings_{};
    ::fixy::topology::StealRingNames names_{};
    CallerPlace caller_ = CallerPlace::none;
    // A plan is a value, so the claim of its cores is a CpuSetClaim beside it
    // (claim_pool_cores below).
    // No byte route builds a plan, so each plan comes from one of its doors.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Claims the cores of a pool of at most count workers in the table of claimed
// CPUs (the claims), and gives the owner of those CPUs.  The pool takes no
// core that holds a claimed CPU, such as the CPU of a stage or of a thread
// that spins, and no core that holds an isolated or a nohz_full CPU of the
// topology, which the deployment keeps for the threads that spin.  A core
// whose trust holds no SMT level counts each CPU as a core, as of_host does.  The
// cores take the order of WorkerPlan::of_host, so the plan of the CPUs of the claim
// has the same workers in the same order.  A host with fewer free cores than
// count gives a claim of fewer CPUs.  Complexity: n log n in the CPUs of the
// mask, one time.
[[nodiscard]] inline CpuSetClaim claim_pool_cores(::foundation::effects::cap::Alloc alloc, CpuClaims& claims,
                                                  ::fixy::topology::Topology const& topology,
                                                  ::fixy::topology::HostTrust const& trust,
                                                  ::fixy::topology::AffinityMask const& allowed,
                                                  WorkerCount count) noexcept {
    using ::foundation::algebra::lattices::AffinityLattice;
    ::fixy::topology::AffinityMask const busy = AffinityLattice::join(
        claims.claimed(), AffinityLattice::join(topology.isolated_cpus(), topology.nohz_full_cpus()));
    ::fixy::topology::AffinityMask const cores =
        ::fixy::topology::one_cpu_of_each_trusted_core(topology, trust, allowed, busy);
    ::fixy::topology::StealOrder const order{alloc, topology, cores};
    return claims.claim_each(order.workers(), count.raw());
}

}  // namespace fixy::concurrent
