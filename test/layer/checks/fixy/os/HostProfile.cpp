// The compile-time checks of fixy/os/HostProfile.h.

#include <fixy/os/HostProfile.h>

namespace fixy::topology {

// A profile owns its matrix, so it moves and does not copy.
static_assert(!std::is_copy_constructible_v<HostProfile>);
static_assert(std::is_nothrow_move_constructible_v<HostProfile>);

// A bandwidth holds its count of threads and three streams of 32 bits with no
// padding.  The empty bandwidth is a default: no thread measured it.
static_assert(sizeof(StreamBandwidth) == 4 * sizeof(std::uint32_t));
static_assert(StreamBandwidth{}
              == StreamBandwidth{StreamThreads{0}, MegabytesPerSecond{0}, MegabytesPerSecond{0},
                                 MegabytesPerSecond{0}});

// Each scope and each arm has a slot.
static_assert(static_cast<std::size_t>(BandwidthScope::Node) + 1 == bandwidth_scope_count);
static_assert(static_cast<std::size_t>(WaitArm::Wfe) + 1 == wait_arm_count);

// A pair that hands off as two cores and keeps its speed shares no core.  A
// pair that hands off in half the time and slows shares one.  A pair between
// the two cannot tell.
static_assert(sibling_confidence_of(SiblingMeasure{Nanoseconds{60}, Nanoseconds{60}, CoRunSpeed{990}})
              == LevelConfidence::contradicted);
static_assert(sibling_confidence_of(SiblingMeasure{Nanoseconds{48}, Nanoseconds{60}, CoRunSpeed{900}})
              == LevelConfidence::contradicted);
static_assert(sibling_confidence_of(SiblingMeasure{Nanoseconds{20}, Nanoseconds{60}, CoRunSpeed{520}})
              == LevelConfidence::measured);
static_assert(sibling_confidence_of(SiblingMeasure{Nanoseconds{30}, Nanoseconds{60}, CoRunSpeed{800}})
              == LevelConfidence::measured);
static_assert(sibling_confidence_of(SiblingMeasure{Nanoseconds{47}, Nanoseconds{60}, CoRunSpeed{990}})
              == LevelConfidence::declared);
static_assert(sibling_confidence_of(SiblingMeasure{Nanoseconds{60}, Nanoseconds{60}, CoRunSpeed{520}})
              == LevelConfidence::declared);
static_assert(sibling_confidence_of(SiblingMeasure{Nanoseconds{20}, Nanoseconds{60}, CoRunSpeed{990}})
              == LevelConfidence::declared);
static_assert(sizeof(SiblingMeasure) == 3 * sizeof(std::uint32_t));

}  // namespace fixy::topology
