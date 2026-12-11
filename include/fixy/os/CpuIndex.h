#pragma once

// The index of a CPU, as the kernel numbers the CPUs from zero.  An index is
// no integer, and its number comes out only through raw().  The scheduling
// doors of fixy/os/Sched.h and the topology of fixy/os/Topology.h name a CPU
// with it, so this header holds it alone and includes no door.

#include <foundation/core/Id.h>

#include <cstdint>

namespace fixy::sched {

struct CpuIndexTag final {};
using CpuIndex = ::foundation::core::Id<CpuIndexTag, std::uint32_t>;

}  // namespace fixy::sched
