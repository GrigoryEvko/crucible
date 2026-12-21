// The compile-time checks of fixy/os/HostProfile.h.

#include <fixy/os/HostProfile.h>

namespace fixy::topology {

// A profile owns its matrix, so it moves and does not copy.
static_assert(!std::is_copy_constructible_v<HostProfile>);
static_assert(std::is_nothrow_move_constructible_v<HostProfile>);

// A bandwidth holds its count of threads and five streams of 32 bits with no
// padding.  The empty bandwidth is a default: no thread measured it.
static_assert(sizeof(StreamBandwidth) == 6 * sizeof(std::uint32_t));
static_assert(StreamBandwidth{}
              == StreamBandwidth{StreamThreads{0}, MegabytesPerSecond{0}, MegabytesPerSecond{0}, MegabytesPerSecond{0},
                                 MegabytesPerSecond{0}, MegabytesPerSecond{0}});

// The floor of a write and of a copy is the larger rate of the two forms,
// and an equal pair gives that rate.
inline constexpr StreamBandwidth kFloorsForCheck{.write = MegabytesPerSecond{24000},
                                                 .copy = MegabytesPerSecond{47000},
                                                 .write_past_caches = MegabytesPerSecond{33000},
                                                 .copy_past_caches = MegabytesPerSecond{40000}};
static_assert(kFloorsForCheck.write_floor() == MegabytesPerSecond{33000});
static_assert(kFloorsForCheck.copy_floor() == MegabytesPerSecond{47000});
static_assert(StreamBandwidth{.write = MegabytesPerSecond{5}, .write_past_caches = MegabytesPerSecond{5}}.write_floor()
              == MegabytesPerSecond{5});

// A ladder holds its count of points, its count of cache points and a rate
// of 32 bits at each point with no padding, and the empty ladder names no
// measure.  Point i is a set of 4 KiB times two to the power i, and the most
// points reach 64 GiB.
static_assert(sizeof(RateLadder) == (2 + ladder_most_points) * sizeof(std::uint32_t));
static_assert(RateLadder{}.points == 0 && RateLadder{}.cache_points == 0 && RateLadder{}.raw_at(0) == 0);
static_assert(RateLadder::set_of_point(0) == 4096 && RateLadder::set_of_point(10) == 4096 * 1024);
static_assert(RateLadder::set_of_point(ladder_most_points - 1) == std::uint64_t{64} << 30);

// The point of a set is the last point whose set is at most the set, so a
// set rounds down to a power of two.  A set below the first point takes the
// first point, and a set past the last point takes the last point.  A cache
// point gives its bytes for each 1000 cycles at the clock, and a memory
// point gives its MB/s at each clock.
inline constexpr RateLadder kLadderForCheck = [] {
    RateLadder ladder{.points = 3, .cache_points = 2};
    ladder.set_cache_rate(0, BytesPerKilocycle{300});
    ladder.set_cache_rate(1, BytesPerKilocycle{200});
    ladder.set_memory_rate(2, MegabytesPerSecond{100});
    return ladder;
}();
static_assert(kLadderForCheck.is_cache_point(1) && !kLadderForCheck.is_cache_point(2));
static_assert(kLadderForCheck.point_of_set(0) == 0 && kLadderForCheck.point_of_set(4096) == 0);
static_assert(kLadderForCheck.point_of_set(8191) == 0 && kLadderForCheck.point_of_set(8192) == 1);
static_assert(kLadderForCheck.point_of_set(16383) == 1 && kLadderForCheck.point_of_set(16384) == 2);
static_assert(kLadderForCheck.point_of_set(std::uint64_t{1} << 40) == 2);
static_assert(kLadderForCheck.rate_of_set(12000, Megahertz{1000}) == MegabytesPerSecond{200});
static_assert(kLadderForCheck.rate_of_set(12000, Megahertz{3000}) == MegabytesPerSecond{600});
static_assert(kLadderForCheck.rate_of_set(std::uint64_t{1} << 40, Megahertz{1000}) == MegabytesPerSecond{100});
static_assert(kLadderForCheck.rate_of_set(std::uint64_t{1} << 40, Megahertz{3000}) == MegabytesPerSecond{100});

// The rate of a set is the fastest rate at its point and at each later
// point, so the rates fall in the order of the sets: a later point measured
// faster bounds each smaller set too, a cache point at its clock and a
// memory point as it is.
inline constexpr RateLadder kUnorderedForCheck = [] {
    RateLadder ladder{.points = 4, .cache_points = 2};
    ladder.set_cache_rate(0, BytesPerKilocycle{100});
    ladder.set_cache_rate(1, BytesPerKilocycle{300});
    ladder.set_memory_rate(2, MegabytesPerSecond{150});
    ladder.set_memory_rate(3, MegabytesPerSecond{500});
    return ladder;
}();
static_assert(kUnorderedForCheck.rate_of_set(4096, Megahertz{1000}) == MegabytesPerSecond{500});
static_assert(kUnorderedForCheck.rate_of_set(4096, Megahertz{2000}) == MegabytesPerSecond{600});
static_assert(kUnorderedForCheck.rate_of_set(16384, Megahertz{1000}) == MegabytesPerSecond{500});
static_assert(kUnorderedForCheck.rate_of_set(std::uint64_t{1} << 40, Megahertz{1000}) == MegabytesPerSecond{500});

// Each scope, each ladder and each arm has a slot.
static_assert(static_cast<std::size_t>(BandwidthScope::Node) + 1 == bandwidth_scope_count);
static_assert(static_cast<std::size_t>(LadderKind::FillPastCaches) + 1 == ladder_kind_count);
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
