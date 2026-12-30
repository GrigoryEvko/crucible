// The parts of the plan of a pool that no count of workers changes: the choice of the
// cores, the masks and the claims of fixy/concurrent/WorkerPlan.h.  No function of this
// file has a contract, so the object of libfixy does not call std::terminate.

#include <fixy/concurrent/WorkerPlan.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent {

namespace {

using ::fixy::topology::AffinityMask;
using ::fixy::topology::CpuDistance;
using ::fixy::topology::CpuIndex;
using ::fixy::topology::HostTrust;
using ::fixy::topology::Topology;
using ::foundation::algebra::lattices::AffinityLattice;

// The first count of the cores, near the starter first (the choice of the cores).  The
// view of the order holds one CPU of each core.  Complexity: linear in the cores.
[[nodiscard]] FixedList<CpuIndex, ::foundation::algebra::lattices::cpu_capacity>
choose_near_cores(Topology const& topology, View<CpuIndex const> cores, Option<CpuIndex> const& starter,
                  std::size_t count) noexcept {
    FixedList<CpuIndex, ::foundation::algebra::lattices::cpu_capacity> chosen{};
    auto const take = [&chosen, count](CpuIndex cpu) noexcept {
        if (chosen.size() < count)
            static_cast<void>(chosen.append(cpu).expect("a mask holds at most cpu_capacity CPUs"));
    };
    if (starter.is_none()) {
        for (CpuIndex const cpu : cores)
            take(cpu);
    }
    for (CpuIndex const here : starter) {
        // The core of the starter counts as its L3 group.
        for (CpuDistance const ring : FixedArray<CpuDistance, 4>{CpuDistance::L3Group, CpuDistance::Node,
                                                                 CpuDistance::Package, CpuDistance::Remote}) {
            for (CpuIndex const cpu : cores) {
                CpuDistance const distance = topology.distance_of(here, cpu);
                bool const is_own_core = distance == CpuDistance::Same || distance == CpuDistance::Sibling;
                if ((is_own_core ? CpuDistance::L3Group : distance) == ring) take(cpu);
            }
        }
    }
    return chosen;
}

}  // namespace

namespace detail {

::foundation::core::Result<AffinityMask, PlanRefusal> choose_plan_cores(::foundation::effects::cap::Alloc alloc,
                                                                        Topology const& topology,
                                                                        HostTrust const& trust, PoolCpus const& cpus,
                                                                        WorkerCount count) noexcept {
    if (topology.source() == Topology::Source::CpuPastCapacity) return err(PlanRefusal::CpuPastCapacity);
    if (topology.source() == Topology::Source::NodePastCapacity) return err(PlanRefusal::NodePastCapacity);
    AffinityMask const cores =
        ::fixy::topology::one_cpu_of_each_trusted_core(topology, trust, cpus.cores, AffinityMask{});
    if (cores.is_empty()) return err(PlanRefusal::NoCpu);
    ::fixy::topology::StealOrder const order{alloc, topology, cores};
    AffinityMask chosen{};
    for (CpuIndex const cpu : choose_near_cores(topology, order.workers(), cpus.starter, count.raw())) {
        chosen =
            AffinityLattice::join(chosen, ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(AffinityMask{}));
    }
    return chosen;
}

HeapArray<AffinityMask> masks_of_groups(::foundation::effects::cap::Alloc alloc, Topology const& topology,
                                        HostTrust const& trust, AffinityMask const& room,
                                        View<WorkerPlace const> places, View<CpuIndex const> cpus) noexcept {
    AffinityMask const kept_free =
        AffinityLattice::join(::fixy::topology::reserved_cpus_of(topology, room), topology.nohz_full_cpus());
    AffinityMask const open = AffinityLattice::difference(room, kept_free);
    // The groups are dense, so the last worker names the last one.
    std::size_t groups = 0;
    for (WorkerPlace const& place : places)
        groups = std::size_t{place.group.raw()} + 1;
    auto const mask_of_group = [&](std::size_t group) noexcept -> AffinityMask {
        std::size_t position = 0;
        for (WorkerPlace const& place : places) {
            if (place.group.raw() == group) break;
            ++position;
        }
        return ::fixy::topology::nearby_cpus_of(topology, trust,
                                                *cpus.get(position).expect("each group of the plan has a worker"),
                                                open.is_empty() ? room : open);
    };
    return ::foundation::core::mint_heap_array_with<AffinityMask>(
        alloc, ::foundation::core::HeapCount<AffinityMask>::expect_fits(groups, "a mask for each group"),
        mask_of_group);
}

}  // namespace detail

CpuSetClaim claim_pool_cores(::foundation::effects::cap::Alloc alloc, CpuClaims& claims, Topology const& topology,
                             HostTrust const& trust, PoolCpus const& cpus, WorkerCount count) noexcept {
    AffinityMask const busy = AffinityLattice::join(
        claims.claimed(), AffinityLattice::join(topology.isolated_cpus(), topology.nohz_full_cpus()));
    AffinityMask const cores = ::fixy::topology::one_cpu_of_each_trusted_core(topology, trust, cpus.cores, busy);
    ::fixy::topology::StealOrder const order{alloc, topology, cores};
    // The list holds each core, near the starter first, so a core that another thread
    // claims at the same time gives its place to the next one.
    auto const near_first = choose_near_cores(topology, order.workers(), cpus.starter, order.count());
    return claims.claim_each(near_first.view(), count.raw());
}

}  // namespace fixy::concurrent
