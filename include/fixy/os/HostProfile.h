#pragma once

// The calibrated profile of a host: what the facts of the topology cannot
// give, measured one time for each host and kept in a file.  A placement or a
// parallelism decision reads it as a fact of the host, and no result bit
// depends on it, because each parallel form gives the bits of one thread for
// each worker count and placement.
//
//   HostIdentity        the identity of the host of a profile: a fold of the
//                       facts of the topology, the release of the kernel and
//                       the model of the CPU
//   host_identity_of(topology, kernel)
//                       the identity of the host of the topology
//   HostProfile         the measures of one host, or the defaults of its facts
//   format_host_profile(alloc, profile)
//                       the text of the file of a profile
//   parse_host_profile(alloc, text, identity)
//                       the profile of a text, or no value for a malformed
//                       text and for a text of another identity
//   load_host_profile(io, block, alloc, path, topology, identity)
//                       the profile of the file at path, or the defaults of
//                       the facts when the file is missing, malformed or stale
//   profile_file_name(identity)
//                       the name of the file of an identity in the directory
//                       of the profiles
//
// Groups
//   The groups of a profile are the units of its latency matrix: the L3
//   groups of the topology, or the groups that the calibration finds from the
//   latencies, when sysfs is flat or not trusted, as in a VM that hides its
//   dies.  The handoff of a group to itself is the latency between two cores
//   of the group.
//
// Defaults
//   A profile with no measure gives the defaults of the facts: a handoff of
//   60 ns in one L3 group, 120 ns in one die, 200 ns in one node and 200 ns
//   times the NUMA distance over 10 across nodes, a stream bandwidth below
//   each part of the bench hosts, and a destructive interference of 128
//   bytes, since the adjacent-line prefetch of an x86 core moves two lines.
//   Each default is on the side that keeps a decision safe: a latency above a
//   measure keeps threads that talk close, and a bandwidth below a measure
//   keeps a loop from more threads than its memory feeds.
//
// File
//   One field on each line, with the identity first, so a reader refuses a
//   file of another host before it reads a measure:
//
//       crucible-host-profile 7
//       host-facts 0123456789abcdef
//       host-kernel 6.17.9-300.fc44.x86_64
//       host-model AMD EPYC 9754 128-Core Processor
//       groups 2
//       group 0 0-7
//       group 1 8-15
//       handoff 0 41 182
//       handoff 1 182 40
//       bandwidth core 1 20000 15000 12000 18000 16000
//       bandwidth die 16 60000 40000 35000 50000 45000
//       bandwidth node 32 300000 200000 180000 250000 220000
//       ladder two-reads 3 2 64000 32000 35000
//       ladder copy 3 2 64000 32000 30000
//       ladder copy-past-caches 3 2 10000 25000 42000
//       ladder fill 3 2 32000 31000 29000
//       ladder fill-past-caches 3 2 7000 20000 43000
//       calibration-loads 2 591 43
//       load-to-use 4000
//       wait pause 31
//       futex-wake 4200
//       interference 128
//       clock 2250
//       covered 0-15
//       trust sibling contradicted
//       trust l3-group measured
//       trust die declared
//       trust node measured
//       end
//
//   The units are nanoseconds, megabytes per second, bytes and megahertz,
//   and thousandths of a cycle of the core for the load-to-use latency.  A
//   bandwidth line gives the count of its threads before its five rates: the
//   read, the plain write, the plain copy, the write past the caches and the
//   copy past the caches.  A calibration on fewer CPUs than a scope holds
//   measures the CPUs that it has, so the count tells which measure a rate
//   is.  A ladder line gives the access pattern, the count of its points and
//   the count of its cache points, then the rate of one core at each point,
//   from a working set of 4 KiB in powers of two.  A cache point gives bytes
//   for each 1000 cycles of the core, and each later point gives megabytes
//   per second (RateLadder).  The line of the calibration loads gives the
//   count of the calibrations whose loads the profile keeps, then the load
//   of the host in each of them, the oldest first, in thousandths of the CPU
//   time of the host (HostLoad).  A wait arm, the futex wake, the load-to-use
//   latency, the clock and the trust are optional lines.  The trust is the
//   line covered, the CPUs that the calibration measured, and a line for
//   each level that it measured.  A level that the file omits stays
//   declared.  The trust speaks only for the covered CPUs (the coverage of
//   fixy/os/MachineModel.h).  A file with trust lines and no line covered,
//   with a line covered and no trust line, or with no line of the
//   calibration loads, reads as no profile.
//
// Version
//   The first line names the version of the format.  A file of another
//   version, such as a file of version 2 with no count of threads in its
//   bandwidth lines, reads as no profile, so the load gives the defaults and
//   never misreads a file.  A file of version 3 measured the write and the
//   copy streams with the memset and the memcpy of the program, so its
//   bandwidth names no floor of the host, and it reads as no profile too.  A
//   file of version 4 measured them with plain stores only, so a copy past
//   the caches went faster than its floor, and it reads as no profile too.  A
//   file of version 5 holds no ladder of rates and no load-to-use latency, so
//   it gives no floor of a row of the bench of the memory, and it reads as no
//   profile too.  A file of version 6 measured its ladders with an end read
//   that left the stores of a sample in flight, so its rates of the stores
//   are above the rates of the core, and it holds no load of the host.  It
//   reads as no profile too, so the fold of the ladders keeps no such rate.

#include <fixy/Core.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/Path.h>
#include <fixy/os/Topology.h>
#include <foundation/NoObject.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Grow.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>

namespace fixy::topology {

struct NanosecondsTag final {};
using Nanoseconds = ::foundation::core::Id<NanosecondsTag, std::uint32_t>;
struct MegabytesPerSecondTag final {};
using MegabytesPerSecond = ::foundation::core::Id<MegabytesPerSecondTag, std::uint32_t>;
struct MegahertzTag final {};
using Megahertz = ::foundation::core::Id<MegahertzTag, std::uint32_t>;

// The position of a group in the groups of a profile.
struct ProfileGroupTag final {};
using ProfileGroup = ::foundation::core::Id<ProfileGroupTag, std::uint16_t>;

// The count of the threads that measured a stream bandwidth.  A count of 0
// names a default, which no calibration measured.
struct StreamThreadsTag final {};
using StreamThreads = ::foundation::core::Id<StreamThreadsTag, std::uint32_t>;

// The bandwidth of one stream of reads, of writes and of copies, and the
// count of the threads that measured it, one on each CPU.  The writes and the
// copies each have two forms: plain stores, which read each line into the
// caches first, and stores past the caches (foundation/os/MemoryLevel.h).
// The floor of a stream is the larger rate of its two forms, the most that
// the threads of the measure got.
//
// A rate belongs to its count of threads.  The calibration puts one thread on
// each core of a die, and it measures no other count there.
struct StreamBandwidth {
    StreamThreads threads{0};
    MegabytesPerSecond read{0};
    MegabytesPerSecond write{0};
    MegabytesPerSecond copy{0};
    MegabytesPerSecond write_past_caches{0};
    MegabytesPerSecond copy_past_caches{0};

    [[nodiscard]] constexpr MegabytesPerSecond write_floor() const noexcept {
        return write.raw() < write_past_caches.raw() ? write_past_caches : write;
    }
    [[nodiscard]] constexpr MegabytesPerSecond copy_floor() const noexcept {
        return copy.raw() < copy_past_caches.raw() ? copy_past_caches : copy;
    }

    [[nodiscard]] friend constexpr bool operator==(StreamBandwidth const&, StreamBandwidth const&) noexcept = default;
};

// The scope of a stream bandwidth: the threads of one core, of one die and of
// one node.
enum class BandwidthScope : std::uint8_t {
    Core,
    Die,
    Node,
};
inline constexpr std::size_t bandwidth_scope_count = 3;

// The access pattern of a ladder of rates: the pattern of a call of a memory
// symbol on one core.  Two reads is the pattern of a compare, which reads
// two ranges.  A copy reads one range and writes another, with plain stores
// or with stores past the caches.  A fill writes one range in the two forms.
enum class LadderKind : std::uint8_t {
    TwoReads,
    Copy,
    CopyPastCaches,
    Fill,
    FillPastCaches,
};
inline constexpr std::size_t ladder_kind_count = 5;

// The working set of the first point of a ladder, and the most points: each
// point holds two times the set of the point before it, so 25 points reach
// 64 GiB.
inline constexpr std::uint64_t ladder_first_bytes = 4096;
inline constexpr std::size_t ladder_most_points = 25;

// A rate of one core in the bytes that it moves in 1000 of its cycles, and a
// latency in thousandths of a cycle of the core.  The rate of a cache and
// the latency of a load from it follow the clock of the core, so they take
// these units, and a time from them takes the clock of the moment.
struct BytesPerKilocycleTag final {};
using BytesPerKilocycle = ::foundation::core::Id<BytesPerKilocycleTag, std::uint32_t>;
struct MillicyclesTag final {};
using Millicycles = ::foundation::core::Id<MillicyclesTag, std::uint32_t>;

// The load of the host while one calibration measured its ladders: the share
// of the CPU time of the host that the processes other than the calibration
// used, in thousandths, from 0 to host_load_most.  The L3 cache and the
// memory are shared, so a rate of a point past the L2 falls with the load.
struct HostLoadTag final {};
using HostLoad = ::foundation::core::Id<HostLoadTag, std::uint16_t>;
inline constexpr std::uint16_t host_load_most = 1000;

// The most calibrations whose loads a profile keeps.  A profile of more
// calibrations keeps the loads of the last ones.
inline constexpr std::size_t calibration_loads_most = 64;

// The rate of one core for one access pattern at each working set of a
// ladder: the bytes that the minimal loop of the pattern reads and writes,
// at the set of ladder_first_bytes times two to the power of the point.  The
// working set of a point is each byte that the loop touches: the two ranges
// of two reads, the two ranges of a copy, the range of a fill.  A ladder of
// 0 points has no measure.
//
// The first cache_points points are the sets that fit in the caches of the
// core, at most the bytes of its L3.  The clock of the core bounds their
// rate, so each holds its rate in bytes for each 1000 cycles of the core.
// Each point past them streams from the memory, whose rate does not follow
// the clock of the core, so it holds its rate in megabytes per second.
struct RateLadder {
    std::uint32_t points = 0;
    std::uint32_t cache_points = 0;
    FixedArray<std::uint32_t, ladder_most_points> rates{};

    // True when the set of a point fits in the caches of the core, so its
    // rate is in bytes for each 1000 cycles.
    [[nodiscard]] constexpr bool is_cache_point(std::size_t point) const noexcept { return point < cache_points; }

    // The value of a point in its own unit, and its write: the text of a
    // profile and the fold of two ladders of the same points read it.
    [[nodiscard]] constexpr std::uint32_t raw_at(std::size_t point) const noexcept {
        return rates.at(Index<ladder_most_points>::check(point).expect("a point below the most points"));
    }
    constexpr void set_raw(std::size_t point, std::uint32_t value) noexcept {
        rates.set(Index<ladder_most_points>::check(point).expect("a point below the most points"), value);
    }

    // The write of the rate of a cache point and of a memory point, each in
    // its own unit.  A rate of the other unit ends the process.
    constexpr void set_cache_rate(std::size_t point, BytesPerKilocycle rate) noexcept {
        CRUCIBLE_PRE(point < cache_points);
        set_raw(point, rate.raw());
    }
    constexpr void set_memory_rate(std::size_t point, MegabytesPerSecond rate) noexcept {
        CRUCIBLE_PRE(point >= cache_points);
        set_raw(point, rate.raw());
    }

    // The rate at a point for a core at a clock, in megabytes per second: a
    // cache point at that clock, and a memory point as it is.  Bytes for each
    // 1000 cycles times millions of cycles in a second, over 1000, is
    // megabytes in a second.
    [[nodiscard]] constexpr MegabytesPerSecond rate_at(std::size_t point, Megahertz clock) const noexcept {
        if (!is_cache_point(point)) return MegabytesPerSecond{raw_at(point)};
        std::uint64_t const rate = std::uint64_t{raw_at(point)} * clock.raw() / 1000;
        return MegabytesPerSecond{saturating_narrow<std::uint32_t>(rate)};
    }

    // The working set of a point.
    [[nodiscard]] static constexpr std::uint64_t set_of_point(std::size_t point) noexcept {
        return ladder_first_bytes << point;
    }

    // The point of a working set: the last point whose set is at most the
    // set, which rounds the set down to a power of two, or the first point
    // for a smaller set.  A smaller set stays in the same or a nearer cache,
    // so the rate at the point is at least the rate at the set, and a floor
    // of a time from it stays a lower bound.  The ladder holds a point.
    // Complexity: at most one step for each point.
    [[nodiscard]] constexpr std::size_t point_of_set(std::uint64_t set_bytes) const noexcept {
        std::size_t point = 0;
        while (point + 1 < points && set_of_point(point + 1) <= set_bytes) {
            ++point;
        }
        return point;
    }

    // The rate of a working set for a core at a clock: the fastest rate at
    // the point of the set and at each later point.  A smaller set is at
    // least as fast as a larger one, so a later point that a calibration
    // measured faster bounds the rate of the set too, and the rates of the
    // sets fall in the order of the sets.  The ladder holds a point.
    // Complexity: at most one step for each point.
    [[nodiscard]] constexpr MegabytesPerSecond rate_of_set(std::uint64_t set_bytes, Megahertz clock) const noexcept {
        MegabytesPerSecond fastest = rate_at(point_of_set(set_bytes), clock);
        for (std::size_t point = point_of_set(set_bytes) + 1; point < points; ++point) {
            MegabytesPerSecond const rate = rate_at(point, clock);
            if (fastest.raw() < rate.raw()) fastest = rate;
        }
        return fastest;
    }

    [[nodiscard]] friend constexpr bool operator==(RateLadder const&, RateLadder const&) noexcept = default;
};

// An arm of a wait: the pause of a spin, the timed waits of AMD and of Intel,
// and the wait for an event of an aarch64 core.
enum class WaitArm : std::uint8_t {
    Pause,
    Mwaitx,
    Umwait,
    Wfe,
};
inline constexpr std::size_t wait_arm_count = 4;

// Whether a profile holds measures or the defaults of the facts.
enum class ProfileOrigin : std::uint8_t {
    Measured,
    Defaults,
};

// The most characters of the kernel release and of the model of an identity.
inline constexpr std::size_t host_identity_text_capacity = 64;

// The identity of the host of a profile.  A profile of another identity is
// stale: its host has other facts, another kernel or another CPU.  It is a
// plain value, and it proves nothing: a profile of a forged identity is a
// profile of measures from another host.
struct HostIdentity {
    std::uint64_t facts = 0;
    FixedText<host_identity_text_capacity> kernel{};
    FixedText<host_identity_text_capacity> model{};

    [[nodiscard]] friend constexpr bool operator==(HostIdentity const&, HostIdentity const&) noexcept = default;
};

// The identity of the host of the topology with the kernel release.  The fold
// of the facts reads the online CPUs, each cache, the cores, the L3 groups,
// the dies, the clusters and the NUMA distances, so a host of other facts
// gives another identity.  A kernel text or a model past the capacity of an
// identity is cut.  Complexity: linear in the caches and the groups times
// their CPUs.
[[nodiscard]] HostIdentity host_identity_of(Topology const& topology, TextView kernel) noexcept;

namespace detail {

// The makes of a profile that give the refusal of the host.
class ProfileMakes;

}  // namespace detail

class HostProfile {
public:
    // The destructive interference of a host with no measure.
    static constexpr std::uint32_t kDefaultInterference = 128;

    // The defaults of the facts of the topology: its L3 groups, or one group
    // of its online CPUs when it names none (the defaults).  Complexity:
    // quadratic in the groups.
    [[nodiscard]] static HostProfile defaults_of(::foundation::effects::cap::Alloc alloc, Topology const& topology,
                                                 HostIdentity const& identity) noexcept;

    // A measured profile of the groups with no measure yet: each handoff 0,
    // each bandwidth 0, no wait arm, no futex wake and no clock, for the
    // calibration and the parse to fill.  Complexity: quadratic in the groups.
    [[nodiscard]] static HostProfile measured_of(::foundation::effects::cap::Alloc alloc, HostIdentity const& identity,
                                                 View<AffinityMask const> groups) noexcept;

    HostProfile(HostProfile&&) noexcept = default;
    HostProfile(HostProfile const&) = delete("a profile owns its matrix, and a copy would allocate with no tag");
    HostProfile&
    operator=(HostProfile const&) = delete("a profile owns its matrix, and a copy would allocate with no tag");
    ~HostProfile() = default;

    [[nodiscard]] ProfileOrigin origin() const noexcept { return origin_; }
    [[nodiscard]] HostIdentity identity() const noexcept { return identity_; }

    // The groups of the matrix, in their order.
    [[nodiscard]] View<AffinityMask const> groups() const& noexcept { return groups_.view(); }
    void groups() const&& = delete("the View names the storage of a temporary profile");

    // The group that holds the CPU, or no value.  Complexity: linear in the
    // groups.
    [[nodiscard]] Option<ProfileGroup> group_of(CpuIndex cpu) const noexcept;

    // The handoff latency of one cache line from a core of one group to a core
    // of the other: the median of the ping-pong of the calibration.  Each group
    // is a group of the profile.
    [[nodiscard]] Nanoseconds handoff(ProfileGroup from, ProfileGroup to) const noexcept;
    void set_handoff(ProfileGroup from, ProfileGroup to, Nanoseconds latency) noexcept;

    [[nodiscard]] StreamBandwidth bandwidth(BandwidthScope scope) const noexcept;
    void set_bandwidth(BandwidthScope scope, StreamBandwidth bandwidth) noexcept;

    // The ladder of the rates of one core for an access pattern.
    [[nodiscard]] RateLadder ladder(LadderKind kind) const noexcept;
    void set_ladder(LadderKind kind, RateLadder const& ladder) noexcept;

    // Each ladder takes the faster rate of a kept profile at each point,
    // where the kept ladder has the same points and the same cache points,
    // and the count of the points that took a kept rate.  Each point keeps
    // its own unit, so a run at a faster clock cannot raise a cache point in
    // megabytes per second.  A kept profile that no calibration measured
    // gives no rate.  A rate that the core reached is a rate that it can
    // reach, so the faster of the two is still at most the best of the core.
    // The loads of the kept calibrations then stand before the loads of this
    // profile, because each of them can hold a rate of the ladders.
    // Complexity: one step for each point of each ladder and for each load.
    [[nodiscard]] std::size_t keep_faster_ladders(HostProfile const& kept) noexcept;

    // The load of the host in each calibration of the ladders, the oldest
    // first: one for each run that the fold of the ladders read, at most the
    // last calibration_loads_most.  A profile whose least load is high holds
    // no rate of a quiet host.  A load is at most host_load_most.
    [[nodiscard]] View<HostLoad const> calibration_loads() const& noexcept { return calibration_loads_.view(); }
    void calibration_loads() const&& = delete("the View names the storage of a temporary profile");
    void add_calibration_load(HostLoad load) noexcept;

    // The load-to-use latency of the cache of level 1 of one core, in
    // thousandths of a cycle of the core: a chase of addresses, where each
    // load gives the address of the next one.
    [[nodiscard]] Option<Millicycles> load_to_use() const noexcept;
    void set_load_to_use(Millicycles latency) noexcept;

    // The cost of a wait arm, or no value for an arm with no measure, such as
    // an arm that the CPU lacks.  For the plain arm Pause it is the time of
    // one turn.  For a word arm it is the wake latency of a store from
    // another core of one L3 group to the end of a wait on the word.
    [[nodiscard]] Option<Nanoseconds> wait_turn(WaitArm arm) const noexcept;
    void set_wait_turn(WaitArm arm, Nanoseconds cost) noexcept;

    // The latency from the wake of a futex to the run of the thread it woke.
    [[nodiscard]] Option<Nanoseconds> futex_wake() const noexcept;
    void set_futex_wake(Nanoseconds latency) noexcept;

    // The distance in bytes below which two writers of two cores slow each
    // other down: 64 or 128.
    [[nodiscard]] std::uint32_t interference_bytes() const noexcept { return interference_; }
    void set_interference_bytes(std::uint32_t bytes) noexcept;

    // The clock of a core under load, where the host gives it.
    [[nodiscard]] Option<Megahertz> clock_under_load() const noexcept;
    void set_clock_under_load(Megahertz clock) noexcept;

    // The trust in each level of the topology that a calibration measured,
    // with the CPUs that it covered, or no value for a profile with no such
    // measure (fixy/os/MachineModel.h).
    [[nodiscard]] Option<MeasuredTrust> trust() const noexcept { return trust_; }
    void set_trust(MeasuredTrust const& trust) noexcept { trust_ = Option<MeasuredTrust>::some(trust); }

private:
    friend class detail::ProfileMakes;

    HostProfile(ProfileOrigin origin, HostIdentity const& identity, HeapArray<AffinityMask>&& groups,
                HeapArray<std::uint32_t>&& handoffs) noexcept;

    [[nodiscard]] std::size_t cell_(ProfileGroup from, ProfileGroup to) const noexcept;

    HostIdentity identity_{};
    HeapArray<AffinityMask, ::foundation::core::WithHolder> groups_{};
    HeapArray<std::uint32_t, ::foundation::core::WithHolder> handoff_ns_{};
    FixedArray<StreamBandwidth, bandwidth_scope_count> bandwidth_{};
    FixedArray<RateLadder, ladder_kind_count> ladders_{};
    FixedList<HostLoad, calibration_loads_most> calibration_loads_{};
    // A wait arm, the futex wake, the load-to-use latency and the clock keep
    // 0 for no measure.
    FixedArray<std::uint32_t, wait_arm_count> wait_ns_{};
    std::uint32_t futex_wake_ns_ = 0;
    std::uint32_t load_to_use_mc_ = 0;
    std::uint32_t interference_ = kDefaultInterference;
    std::uint32_t clock_mhz_ = 0;
    Option<MeasuredTrust> trust_{};
    ProfileOrigin origin_ = ProfileOrigin::Defaults;
};

// What a try form of a profile gives: its value, or the refusal of the host of a
// take of the storage.  Each plain form is its try form, and a refusal ends the
// process there.
template <class Value>
using ProfileTake = Result<Value, ::foundation::alloc::AllocError>;

// The makes of a profile that give the refusal of the host: the try forms of
// defaults_of and measured_of of HostProfile.  The class stands after the profile,
// because a Result needs a complete class.
class detail::ProfileMakes final : ::foundation::NoObject<ProfileMakes> {
public:
    [[nodiscard]] static ProfileTake<HostProfile> try_defaults_of(::foundation::effects::cap::Alloc alloc,
                                                                  Topology const& topology,
                                                                  HostIdentity const& identity) noexcept;
    [[nodiscard]] static ProfileTake<HostProfile> try_measured_of(::foundation::effects::cap::Alloc alloc,
                                                                  HostIdentity const& identity,
                                                                  View<AffinityMask const> groups) noexcept;
};

// The trust of the host: the trust that the profile measured on the CPUs
// that it covered, and the default of the SMT declaration of the host on
// each other CPU, or on each CPU when the profile measured none (the
// coverage of fixy/os/MachineModel.h).
[[nodiscard]] inline HostTrust trust_of(HostProfile const& profile, SmtDeclaration smt) noexcept {
    return profile.trust().match(
        [smt](MeasuredTrust measured) noexcept { return HostTrust::of_measure(measured, smt); },
        [smt]() noexcept { return HostTrust::of_declaration(smt); });
}

// The speed of a loop on the multiplier of a core while a second such loop
// runs on another CPU, in thousandths of its speed alone: about 1000 when
// the two CPUs share no core, and about 500 when they share one.
struct CoRunSpeedTag final {};
using CoRunSpeed = ::foundation::core::Id<CoRunSpeedTag, std::uint32_t>;

// The measure of one SMT pair of a group: the handoff of a line between the
// pair, the handoff between the first CPU of the pair and a CPU of another
// core of the group, and the speed of the pair when both run a loop.
struct SiblingMeasure {
    Nanoseconds pair_handoff{0};
    Nanoseconds core_handoff{0};
    CoRunSpeed co_run{0};

    [[nodiscard]] friend constexpr bool operator==(SiblingMeasure const&, SiblingMeasure const&) noexcept = default;
};

// The confidence of the SMT level from the measure of one pair.  A pair that
// hands off a line in 80 % or more of the time of two cores, and keeps 90 %
// or more of its speed beside its sibling, shares no core: contradicted.  A
// pair that hands off in half the time of two cores or less, and keeps 80 %
// or less of its speed, shares one: measured.  Each other measure cannot tell,
// and gives declared, which keeps the kept confidence (observe_confidence).
[[nodiscard]] constexpr LevelConfidence sibling_confidence_of(SiblingMeasure measure) noexcept {
    std::uint64_t const pair = measure.pair_handoff.raw();
    std::uint64_t const core = measure.core_handoff.raw();
    bool const is_core_handoff = pair * 10 >= core * 8;
    bool const is_shared_handoff = pair * 2 <= core;
    if (is_core_handoff && measure.co_run.raw() >= 900) return LevelConfidence::contradicted;
    if (is_shared_handoff && measure.co_run.raw() <= 800) return LevelConfidence::measured;
    return LevelConfidence::declared;
}

// The confidence of the L3 group level from the handoff matrix of a profile:
// measured when the handoff in each group is below three quarters of each
// handoff out of it, contradicted when a pair of groups breaks that, and
// declared when the profile cannot tell: one group, or no group with a
// handoff inside it.  Complexity: quadratic in the groups.
[[nodiscard]] LevelConfidence group_confidence_of(HostProfile const& profile) noexcept;

// The largest file of a profile in bytes: a matrix of more than 150 groups.
inline constexpr std::size_t host_profile_capacity = std::size_t{1} << 18;

// The text of the file of a profile (the file), or Full when it passes the
// largest file of a profile.  Complexity: quadratic in the groups.
[[nodiscard]] Result<::foundation::core::HeapText, Full<char>>
format_host_profile(::foundation::effects::cap::Alloc alloc, HostProfile const& profile) noexcept;

// The profile of a text, or no value for a malformed text, a text of another
// identity and a text of another version.  Complexity: linear in the text,
// and quadratic in the groups.
[[nodiscard]] Option<HostProfile> parse_host_profile(::foundation::effects::cap::Alloc alloc, TextView text,
                                                     HostIdentity const& identity) noexcept;
[[nodiscard]] ProfileTake<Option<HostProfile>>
try_parse_host_profile(::foundation::effects::cap::Alloc alloc, TextView text, HostIdentity const& identity) noexcept;

// The profile of the file at path when it holds the identity, else the
// defaults of the facts of the topology.  Complexity: one read of the file
// and its parse.
[[nodiscard]] HostProfile load_host_profile(::foundation::effects::cap::IO io, ::foundation::effects::cap::Block block,
                                            ::foundation::effects::cap::Alloc alloc,
                                            ::foundation::os::AbsoluteCText path, Topology const& topology,
                                            HostIdentity const& identity) noexcept;
[[nodiscard]] ProfileTake<HostProfile>
try_load_host_profile(::foundation::effects::cap::IO io, ::foundation::effects::cap::Block block,
                      ::foundation::effects::cap::Alloc alloc, ::foundation::os::AbsoluteCText path,
                      Topology const& topology, HostIdentity const& identity) noexcept;

// The name of the file of the profile of an identity: "host-" and the 16 hex
// digits of a fold of the identity, and ".profile".
[[nodiscard]] FixedText<32> profile_file_name(HostIdentity const& identity) noexcept;

// The path of the directory of the host profiles.  The entry of a program
// gives the directory: the vessel builds the directory of the user in Python,
// and loop bench gives it to a bench as an argument.  The base computes no
// path of the cache of a user.
using ProfileDirectory = ::foundation::os::PathText<kPathBytes>;

// The release of the running kernel, as /proc/sys/kernel/osrelease gives it,
// or "unknown" when the file cannot be read.  One read of the file.
[[nodiscard]] FixedText<64> read_kernel_release(::foundation::effects::cap::IO io,
                                                ::foundation::effects::cap::Block block) noexcept;

// The profile of the host of the topology in the directory: the file of the
// identity of the facts and of the running kernel.  A missing, stale, old or
// malformed file, and no directory, give the defaults of the facts, and never
// a part of a file.  Complexity: two reads of a file and the parse of one.
[[nodiscard]] HostProfile load_host_profile_in(::foundation::effects::cap::IO io,
                                               ::foundation::effects::cap::Block block,
                                               ::foundation::effects::cap::Alloc alloc, Topology const& topology,
                                               Option<ProfileDirectory> const& directory) noexcept;
[[nodiscard]] ProfileTake<HostProfile> try_load_host_profile_in(::foundation::effects::cap::IO io,
                                                                ::foundation::effects::cap::Block block,
                                                                ::foundation::effects::cap::Alloc alloc,
                                                                Topology const& topology,
                                                                Option<ProfileDirectory> const& directory) noexcept;

}  // namespace fixy::topology
