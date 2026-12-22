// The count of the cores of an L3 group of fixy/os/MachineModel.h.  The load of
// the host facts calls it one time for the process, so each unit that loads the
// facts calls this one body.

#include <fixy/os/MachineModel.h>

#include <fixy/Core.h>
#include <fixy/os/Topology.h>

#include <cstddef>

namespace fixy::topology {

std::size_t largest_l3_group_cores(Topology const& topology, HostTrust const& trust) noexcept {
    std::size_t largest = 0;
    for (AffinityMask const& group : topology.l3_groups()) {
        largest = ::fixy::max(
            largest, std::size_t{one_cpu_of_each_trusted_core(topology, trust, group, AffinityMask{}).popcount()});
    }
    if (largest != 0) return largest;
    return one_cpu_of_each_trusted_core(topology, trust, topology.online_cpus(), AffinityMask{}).popcount();
}

}  // namespace fixy::topology
