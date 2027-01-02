// The compile-time checks of foundation/os/CpuNode.h.

#include <foundation/os/CpuNode.h>

#include <cstdint>
#include <type_traits>

namespace foundation::os {

// A word of zero bytes reads the node through the system, so a range that no thread opened gives a correct node.
static_assert(CpuNodeWay{} == CpuNodeWay::system_door);

// The way is one word of the page of a home.
static_assert(std::is_same_v<std::underlying_type_t<CpuNodeWay>, std::uint32_t>);

// RDPID gives the node in the 20 bits above the CPU, so no answer of it is the number that no node has.
static_assert(kNoCpuNode > (std::uint32_t{0xFFFFFFFF} >> 12));

}  // namespace foundation::os
