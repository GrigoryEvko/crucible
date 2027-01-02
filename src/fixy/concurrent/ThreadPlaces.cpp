// The places of the threads that talk (fixy/concurrent/ThreadPlaces.h), and the call
// of the thread door that uses them.  No function of this file has a contract, so the
// object of libfixy does not call std::terminate.

#include <fixy/concurrent/ThreadPlaces.h>

#include <fixy/Core.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/StageCpus.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/StarterMask.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Topology.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/List.h>
#include <foundation/os/Vdso.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent {

namespace {

using ::foundation::algebra::lattices::AffinityLattice;
using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::algebra::lattices::CpuIndex;
using ::fixy::thread::TalkGroup;
using ::fixy::thread::ThreadPlace;
using ::fixy::topology::CpuDistance;
using ::fixy::topology::HostTrust;
using ::fixy::topology::Topology;

// The cores that the threads of one call claim, one CPU for each core.
using CoreList = ::fixy::FixedList<CpuIndex, ::foundation::algebra::lattices::cpu_capacity>;

// The free cores of an L3 group: one usable CPU of each core that busy does not hold.
// Empty for a group that the trust of the host does not hold, and for a group with one
// usable core, because its mask would be a pin on that core.  Complexity: linear in the
// CPUs of the group, times the siblings of a CPU.
[[nodiscard]] AffinityMask free_cores_of(Topology const& host, HostTrust const& trust, AffinityMask const& group,
                                         AffinityMask const& usable, AffinityMask const& busy) noexcept {
    AffinityMask const cpus = AffinityLattice::meet(group, usable);
    bool const is_group = cpus.first().match(
        [&host, &trust, &cpus](CpuIndex cpu) noexcept {
            return trust.trust_of_core(host, cpu).is_trusted(::fixy::topology::TopologyLevel::l3_group)
                && ::fixy::topology::holds_second_core(host, trust, cpu, cpus);
        },
        []() noexcept { return false; });
    return is_group ? ::fixy::topology::one_cpu_of_each_trusted_core(host, trust, cpus, busy) : AffinityMask{};
}

// The free cores of each L3 group of the host.  Complexity: linear in the CPUs of the
// host, times the siblings of a CPU.
[[nodiscard]] AffinityMask free_cores_of_host(Topology const& host, HostTrust const& trust, AffinityMask const& usable,
                                              AffinityMask const& busy) noexcept {
    AffinityMask cores{};
    for (AffinityMask const& group : host.l3_groups()) {
        cores = AffinityLattice::join(cores, free_cores_of(host, trust, group, usable, busy));
    }
    return cores;
}

// The open cores of the L3 group that takes the next threads of a group: the most of
// the wanted threads, and then the nearest to the starter.  Empty when open is empty.
// Complexity: linear in the L3 groups.
[[nodiscard]] AffinityMask choose_l3_cores(Topology const& host, CpuIndex starter, AffinityMask const& open,
                                           std::size_t wanted) noexcept {
    AffinityMask best{};
    std::size_t best_count = 0;
    CpuDistance best_distance = CpuDistance::Remote;
    for (AffinityMask const& group : host.l3_groups()) {
        AffinityMask const cores = AffinityLattice::meet(group, open);
        std::size_t const count = ::fixy::min(std::size_t{cores.popcount()}, wanted);
        for (CpuIndex const core : cores.first()) {
            CpuDistance const distance = host.distance_of(starter, core);
            if (count < best_count || (count == best_count && distance >= best_distance)) continue;
            best = cores;
            best_count = count;
            best_distance = distance;
        }
    }
    return best;
}

// The count of the threads of a group.  Complexity: linear in the places.
[[nodiscard]] std::size_t count_threads_of(::fixy::View<ThreadPlace> places, TalkGroup group) noexcept {
    std::size_t count = 0;
    for (ThreadPlace const& place : places) {
        if (place.group == group) ++count;
    }
    return count;
}

// The CPUs that the threads of a call can take, and how the threads take them.
struct UsableCpus {
    AffinityMask cpus{};
    // True for isolated CPUs, where each thread takes one CPU.
    bool is_isolated = false;
};

// The CPUs of the starter that Linux balances, or the isolated ones when it has no
// other.
[[nodiscard]] UsableCpus usable_cpus_of(Topology const& host, AffinityMask const& allowed) noexcept {
    AffinityMask const isolated = ::fixy::topology::reserved_cpus_of(host, allowed);
    AffinityMask const balanced = AffinityLattice::difference(allowed, isolated);
    return balanced.is_empty() ? UsableCpus{.cpus = isolated, .is_isolated = true} : UsableCpus{.cpus = balanced};
}

[[nodiscard]] AffinityMask mask_with(CpuIndex cpu) noexcept {
    return ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(AffinityMask{});
}

// The mask of a thread that claims the core.
[[nodiscard]] AffinityMask mask_near(Topology const& host, UsableCpus const& usable, CpuIndex core) noexcept {
    if (usable.is_isolated) return mask_with(core);
    return AffinityLattice::meet(::fixy::topology::l3_group_of(host, core).value_or(AffinityMask{}), usable.cpus);
}

}  // namespace

CpuSetClaim place_talking_threads(CpuClaims& claims, Topology const& host, HostTrust const& trust,
                                  StarterPlace const& starter, ::fixy::View<ThreadPlace> places) noexcept {
    UsableCpus const usable = usable_cpus_of(host, starter.allowed);
    AffinityMask const home = ::fixy::topology::l3_group_of(host, starter.cpu).value_or(AffinityMask{});
    AffinityMask busy = claims.claimed();
    CoreList claimed{};
    for (ThreadPlace const& first : places) {
        // The first body of a group finds no core in its place, and each later body of
        // the group has one, or the group has no place.
        std::size_t wanted = count_threads_of(places, first.group);
        if (first.core.is_some() || wanted < 2) continue;
        // The group of the starter is the best one when it has room, so the walk of the
        // host is only for the other case.
        AffinityMask cores = free_cores_of(host, trust, home, usable.cpus, busy);
        AffinityMask open = cores;
        if (cores.popcount() < wanted) {
            open = free_cores_of_host(host, trust, usable.cpus, busy);
            if (open.popcount() < wanted) continue;
            cores = AffinityMask{};
        }
        for (ThreadPlace& place : places) {
            if (place.group != first.group) continue;
            if (cores.is_empty()) cores = choose_l3_cores(host, starter.cpu, open, wanted);
            for (CpuIndex const core : cores.first()) {
                place.core = ::fixy::some(core);
                place.cpus = mask_near(host, usable, core);
                place.allowed = starter.allowed;
                static_cast<void>(claimed.append(core).expect("the threads claim at most each CPU of a mask"));
                cores = AffinityLattice::difference(cores, mask_with(core));
                open = AffinityLattice::difference(open, mask_with(core));
                busy = AffinityLattice::join(busy, mask_with(core));
                --wanted;
            }
        }
    }
    CpuSetClaim claim = claims.claim_each(claimed.view(), claimed.size());
    for (ThreadPlace& place : places) {
        bool const is_lost = place.core.match([&claim](CpuIndex core) noexcept { return !claim.cpus().holds(core); },
                                              []() noexcept { return false; });
        if (is_lost) place = ThreadPlace{.group = place.group};
    }
    return claim;
}

namespace {

// The places of the threads on the host of the process, and the claim of their cores.
// No claim before the load of the host facts, and when the kernel does not tell the
// CPUs of the caller.
[[nodiscard]] CpuSetClaim place_on_this_host(::fixy::View<ThreadPlace> places) noexcept {
    return ParallelismRule::with_host_topology(
        [places](Topology const& host) noexcept -> CpuSetClaim {
            AffinityMask const allowed = ::fixy::thread::detail::read_starter_cpus();
            return ::foundation::os::read_current_cpu_place().match(
                [places, &host, &allowed](::foundation::os::CpuPlace here) noexcept -> CpuSetClaim {
                    return place_talking_threads(*process_cpu_claims(), host, ParallelismRule::host_trust(),
                                                 StarterPlace{.allowed = allowed, .cpu = CpuIndex{here.cpu}}, places);
                },
                [](::foundation::os::Errno) noexcept -> CpuSetClaim { return CpuSetClaim::none(); });
        },
        []() noexcept -> CpuSetClaim { return CpuSetClaim::none(); });
}

}  // namespace

bool is_in_other_l3_group(CpuIndex other) noexcept {
    return ParallelismRule::with_host_topology(
        [other](Topology const& host) noexcept {
            return ::foundation::os::read_current_cpu_place().match(
                [other, &host](::foundation::os::CpuPlace here) noexcept {
                    return ::fixy::topology::are_in_two_l3_groups(host, ParallelismRule::host_trust(),
                                                                  CpuIndex{here.cpu}, other);
                },
                [](::foundation::os::Errno) noexcept { return false; });
        },
        []() noexcept { return false; });
}

}  // namespace fixy::concurrent

namespace fixy::thread::detail {

::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
run_talking_thread_tasks(::foundation::core::View<thread_task> tasks,
                         ::foundation::core::View<ThreadPlace> places CRUCIBLE_LIFETIMEBOUND,
                         ThreadOptions const& options, ::foundation::core::Alloc alloc) noexcept {
    // The claim ends after the joins, so no other call takes the cores before.
    [[maybe_unused]] ::fixy::concurrent::CpuSetClaim const claim = options.affinity.is_empty()
                                                                     ? ::fixy::concurrent::place_on_this_host(places)
                                                                     : ::fixy::concurrent::CpuSetClaim::none();
    std::size_t position = 0;
    for (ThreadPlace const& place : places) {
        for (auto const task : tasks.get(position)) {
            task->place = &place;
        }
        ++position;
    }
    return run_thread_tasks(tasks, options, alloc);
}

}  // namespace fixy::thread::detail

namespace fixy::thread {

::foundation::core::Option<BeginCpus> read_begin_cpus(ThreadOptions const& options) noexcept {
    using ::fixy::concurrent::ParallelismRule;
    using ::foundation::algebra::lattices::AffinityMask;
    using ::foundation::algebra::lattices::CpuIndex;
    bool const is_near = options.begin.match(
        [](ThreadBegin begin) noexcept { return begin == ThreadBegin::NearStarter; }, []() noexcept { return true; });
    if (!is_near || !options.affinity.is_empty()) return ::foundation::core::none;
    return ParallelismRule::with_host_topology(
        [](::fixy::topology::Topology const& host) noexcept -> ::fixy::Option<BeginCpus> {
            AffinityMask const allowed = detail::read_starter_cpus();
            if (allowed.is_empty()) return ::fixy::none;
            return ::foundation::os::read_current_cpu_place().match(
                [&host, &allowed](::foundation::os::CpuPlace here) noexcept -> ::fixy::Option<BeginCpus> {
                    ::fixy::topology::HostTrust const trust = ParallelismRule::host_trust();
                    AffinityMask const near =
                        ::fixy::topology::nearby_cpus_of(host, trust, CpuIndex{here.cpu}, allowed);
                    AffinityMask const cores =
                        ::fixy::topology::one_cpu_of_each_trusted_core(host, trust, near, AffinityMask{});
                    return ::fixy::some(
                        BeginCpus{.allowed = allowed,
                                  .near = near,
                                  .near_cores = cores.popcount(),
                                  .node = ::fixy::topology::node_cpus_of(host, trust, CpuIndex{here.cpu}, allowed)});
                },
                [](::foundation::os::Errno) noexcept -> ::fixy::Option<BeginCpus> { return ::fixy::none; });
        },
        []() noexcept -> ::fixy::Option<BeginCpus> { return ::fixy::none; });
}

}  // namespace fixy::thread
