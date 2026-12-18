// The compile-time checks of fixy/os/HostProfile.h.

#include <fixy/os/HostProfile.h>

namespace fixy::topology {

// A profile owns its matrix, so it moves and does not copy.
static_assert(!std::is_copy_constructible_v<HostProfile>);
static_assert(std::is_nothrow_move_constructible_v<HostProfile>);

// A bandwidth holds three streams of 32 bits with no padding.
static_assert(sizeof(StreamBandwidth) == 3 * sizeof(std::uint32_t));
static_assert(StreamBandwidth{}
              == StreamBandwidth{MegabytesPerSecond{0}, MegabytesPerSecond{0}, MegabytesPerSecond{0}});

// Each scope and each arm has a slot.
static_assert(static_cast<std::size_t>(BandwidthScope::Node) + 1 == bandwidth_scope_count);
static_assert(static_cast<std::size_t>(WaitArm::Wfe) + 1 == wait_arm_count);

}  // namespace fixy::topology
