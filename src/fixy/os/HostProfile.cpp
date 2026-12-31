#include <fixy/os/HostProfile.h>

#include <foundation/core/Algorithms.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Ref.h>
#include <foundation/os/File.h>
#include <foundation/reflect/Mix.h>

#include <cstddef>
#include <cstdint>
#include <utility>

// The profile of a host (fixy/os/HostProfile.h): its identity, its defaults,
// its text and its parse.  The parse reads each line one time, and it refuses
// a text of another identity before it reads a measure.

namespace fixy::topology {

namespace {

namespace base_core = ::foundation::core;
using Alloc = ::foundation::effects::cap::Alloc;
using detail::ProfileMakes;

// The version of the text of a profile.  Version 7 holds the load of the host
// in each calibration of the ladders, and its calibration drains the stores
// of each sample before the end read.  Version 6 had the ladders of the
// rates of one core for each access pattern of a memory symbol and the
// load-to-use latency of its cache of level 1, in cycles of the core for the
// caches, with no such drain and no load.  Version 5 measured the write and
// the copy streams with loops of the calibration in two forms, with plain
// stores and with stores past the caches.  Version 4 measured only the plain
// stores, and version 3 measured the memset and the memcpy of the program.
constexpr TextView kHeader{"crucible-host-profile 7"};

// The end of the process when a load with no error meets a refusal.
constexpr Fmt<> kNoMemoryOfAProfile{"the host gives the memory of a profile of the host"};

// The most groups of a profile: one for each CPU of a mask.
constexpr std::size_t kMostGroups = ::foundation::algebra::lattices::cpu_capacity;

// The defaults of the handoff, in nanoseconds (the defaults).
constexpr std::uint32_t kGroupHandoff = 60;
constexpr std::uint32_t kDieHandoff = 120;
constexpr std::uint32_t kNodeHandoff = 200;

// The defaults of the bandwidth of each scope, in megabytes per second (the
// defaults).  No calibration measured them, so each has a count of 0 threads.
// The stores past the caches take the rates of the plain stores.
constexpr StreamBandwidth kCoreBandwidth{.read = MegabytesPerSecond{8000},
                                         .write = MegabytesPerSecond{4000},
                                         .copy = MegabytesPerSecond{4000},
                                         .write_past_caches = MegabytesPerSecond{4000},
                                         .copy_past_caches = MegabytesPerSecond{4000}};
constexpr StreamBandwidth kDieBandwidth{.read = MegabytesPerSecond{30000},
                                        .write = MegabytesPerSecond{15000},
                                        .copy = MegabytesPerSecond{15000},
                                        .write_past_caches = MegabytesPerSecond{15000},
                                        .copy_past_caches = MegabytesPerSecond{15000}};
constexpr StreamBandwidth kNodeBandwidth{.read = MegabytesPerSecond{60000},
                                         .write = MegabytesPerSecond{30000},
                                         .copy = MegabytesPerSecond{30000},
                                         .write_past_caches = MegabytesPerSecond{30000},
                                         .copy_past_caches = MegabytesPerSecond{30000}};

// The names of the scopes and of the wait arms in the text, in the order of
// their enumerators.
constexpr FixedArray<TextView, bandwidth_scope_count> kScopeNames{"core", "die", "node"};
constexpr FixedArray<TextView, ladder_kind_count> kLadderNames{"two-reads", "copy", "copy-past-caches", "fill",
                                                               "fill-past-caches"};
constexpr FixedArray<TextView, wait_arm_count> kArmNames{"pause", "mwaitx", "umwait", "wfe"};

// The names of the levels and of the confidences of a trust in the text, in
// the order of their enumerators.
constexpr FixedArray<TopologyLevel, topology_level_count> kLevels{TopologyLevel::sibling, TopologyLevel::l3_group,
                                                                  TopologyLevel::die, TopologyLevel::node};
constexpr FixedArray<TextView, topology_level_count> kLevelNames{
    level_name(TopologyLevel::sibling), level_name(TopologyLevel::l3_group), level_name(TopologyLevel::die),
    level_name(TopologyLevel::node)};
constexpr FixedArray<TextView, level_confidence_count> kConfidenceNames{
    confidence_name(LevelConfidence::declared), confidence_name(LevelConfidence::unconfirmed),
    confidence_name(LevelConfidence::measured), confidence_name(LevelConfidence::stable),
    confidence_name(LevelConfidence::contradicted)};

// One step of the fold of an identity.
[[nodiscard]] std::uint64_t fold(std::uint64_t state, std::uint64_t value) noexcept {
    return ::foundation::reflect::combine_ids(state, value);
}

// The fold of the CPUs of a mask, closed by a mark, so two masks of one fold
// never read as one mask.
[[nodiscard]] std::uint64_t fold_mask(std::uint64_t state, AffinityMask const& mask) noexcept {
    for (CpuIndex const cpu : mask) {
        state = fold(state, std::uint64_t{cpu.raw()} + 1);
    }
    return fold(state, 0xFFFFFFFFFFFF);
}

// The fold of each mask of a view.
[[nodiscard]] std::uint64_t fold_masks(std::uint64_t state, View<AffinityMask const> masks) noexcept {
    for (AffinityMask const& mask : masks) {
        state = fold_mask(state, mask);
    }
    return fold(state, masks.size());
}

// The text of an identity field: the text, cut to the capacity of an
// identity, with each line end and each character below a space dropped, so a
// field stays on its one line of the file.
[[nodiscard]] FixedText<host_identity_text_capacity> identity_text_of(TextView text) noexcept {
    FixedText<host_identity_text_capacity> kept{};
    for (char const character : text) {
        if (base_core::bit_cast<std::uint8_t>(character) < 0x20) continue;
        if (kept.append(character).is_err()) break;
    }
    return kept;
}

// The default handoff between two groups, from the facts of their first CPUs
// (the defaults).
[[nodiscard]] std::uint32_t default_handoff(Topology const& topology, CpuIndex from, CpuIndex to,
                                            bool is_one_group) noexcept {
    if (is_one_group) return kGroupHandoff;
    bool const is_one_die = topology.die_of(from).is_some_and([&topology, to](DieSlot die) noexcept {
        return topology.die_of(to).is_some_and([die](DieSlot other) noexcept { return other == die; });
    });
    if (is_one_die) return kDieHandoff;
    Option<NumaNodeId> const from_node = topology.numa_node_of_cpu(from);
    Option<NumaNodeId> const to_node = topology.numa_node_of_cpu(to);
    if (from_node.is_none() || to_node.is_none() || from_node == to_node) return kNodeHandoff;
    std::uint32_t const distance =
        Option<NumaNodeId>{from_node}
            .and_then([&topology, &to_node](NumaNodeId node) noexcept {
                return topology.numa_distance(node, Option<NumaNodeId>{to_node}.expect("the test above found it"));
            })
            .map([](NumaDistance held) noexcept { return std::uint32_t{held.raw()}; })
            .value_or(20);
    return kNodeHandoff * distance / 10;
}

// Appends the text to the profile text, and marks a text past the capacity.
struct ProfileWriter {
    Alloc alloc;
    base_core::GrowTextOf<base_core::HandedOn> text = base_core::mint_grow_text(host_profile_capacity);
    bool is_full = false;

    void add(TextView piece) noexcept { is_full = is_full || text.append(alloc, piece).is_err(); }

    void add_number(std::uint64_t value) noexcept {
        FixedText<24> digits{};
        static_cast<void>(format(digits, "{}", value).expect("a number fits 24 characters"));
        add(digits.view());
    }

    // Appends the CPUs of a mask as a list of sysfs, such as "0-7,16", one
    // entry for each run of the mask (walk_cpu_runs of fixy/os/CpuList.h).
    void add_cpus(AffinityMask const& mask) noexcept {
        bool is_first = true;
        walk_cpu_runs(mask, [this, &is_first](std::uint32_t first, std::uint32_t last) noexcept {
            if (!is_first) add(TextView{","});
            is_first = false;
            add_number(first);
            if (last != first) {
                add(TextView{"-"});
                add_number(last);
            }
        });
    }
};

// The lines of a text, one at a time, with no line end.
class LineReader {
public:
    explicit LineReader(TextView text) noexcept : rest_{text} {}

    [[nodiscard]] Option<TextView> next() noexcept {
        if (rest_.size() == 0) return none;
        std::size_t const end = base_core::find(rest_, '\n').value_or(rest_.size());
        TextView const line = rest_.prefix_up_to(end);
        rest_ = end == rest_.size() ? TextView{} : rest_.suffix_after(end + 1);
        return Option<TextView>::some(line);
    }

private:
    TextView rest_{};
};

// The first word of a line and the text after its space.
struct Split {
    TextView head{};
    TextView tail{};
};

[[nodiscard]] Split split_word(TextView line) noexcept {
    std::size_t const space = base_core::find(line, ' ').value_or(line.size());
    if (space == line.size()) return Split{.head = line, .tail = TextView{}};
    return Split{.head = line.prefix_up_to(space), .tail = line.suffix_after(space + 1)};
}

// The number of the first word of the text, and the text after it.
struct ParsedNumber {
    Option<std::uint64_t> value{};
    TextView tail{};
};

[[nodiscard]] ParsedNumber number_of(TextView text) noexcept {
    Split const split = split_word(text);
    return ParsedNumber{
        .value = base_core::parse<std::uint64_t>(split.head).ok(),
        .tail = split.tail,
    };
}

// The number of the first word below the limit, as an Option of 32 bits.
[[nodiscard]] Option<std::uint32_t> small_number(Option<std::uint64_t> const& value, std::uint64_t limit) noexcept {
    for (std::uint64_t const held : value) {
        if (held < limit) return base_core::narrow<std::uint32_t>(held);
    }
    return none;
}

// The position of a name in a table of names, or no value.
template <std::size_t Count>
[[nodiscard]] Option<std::size_t> position_of(FixedArray<TextView, Count> const& names, TextView name) noexcept {
    std::size_t position = 0;
    for (TextView const held : names) {
        if (held == name) return Option<std::size_t>::some(position);
        ++position;
    }
    return none;
}

// The state of a parse: the identity fields read, the count of the groups,
// the groups and the rows read, and whether the text ended with its end line.
struct ParseState {
    bool is_header = false;
    bool is_end = false;
    bool is_malformed = false;
    std::uint64_t facts = 0;
    FixedText<host_identity_text_capacity> kernel{};
    FixedText<host_identity_text_capacity> model{};
    std::size_t group_count = 0;
    std::size_t groups_read = 0;
    std::size_t rows_read = 0;
    bool has_loads = false;
    // The trust lines read, and the CPUs of the line covered.
    Option<LevelTrust> levels{};
    Option<AffinityMask> covered{};
};

}  // namespace

HostIdentity host_identity_of(Topology const& topology, TextView kernel) noexcept {
    std::uint64_t state = fold(0x9E3779B97F4A7C15ULL, topology.online_cpus().popcount());
    state = fold_mask(state, topology.online_cpus());
    for (CacheGroup const& cache : topology.cache_groups()) {
        state = fold(state, cache.level.raw());
        state = fold(state, static_cast<std::uint16_t>(cache.kind));
        state = fold(state, cache.size_bytes);
        state = fold(state, cache.line_bytes);
        state = fold_mask(state, cache.cpus);
    }
    state = fold(state, topology.num_cores());
    state = fold_masks(state, topology.l3_groups());
    state = fold_masks(state, topology.dies());
    state = fold_masks(state, topology.clusters());
    for (NumaNodeId const from : topology.numa_node_ids()) {
        state = fold(state, from.raw());
        state = fold_mask(state, topology.cores_on_node(from));
        for (NumaNodeId const to : topology.numa_node_ids()) {
            state = fold(state, topology.numa_distance(from, to)
                                    .map([](NumaDistance distance) noexcept { return std::uint64_t{distance.raw()}; })
                                    .value_or(0));
        }
    }
    return HostIdentity{
        .facts = state, .kernel = identity_text_of(kernel), .model = identity_text_of(topology.cpu_model_name())};
}

HostProfile::HostProfile(ProfileOrigin origin, HostIdentity const& identity, HeapArray<AffinityMask>&& groups,
                         HeapArray<std::uint32_t>&& handoffs) noexcept
    : identity_{identity}, groups_{std::move(groups)}, handoff_ns_{std::move(handoffs)}, origin_{origin} {}

HostProfile HostProfile::defaults_of(Alloc alloc, Topology const& topology, HostIdentity const& identity) noexcept {
    return ProfileMakes::try_defaults_of(alloc, topology, identity).expect(kNoMemoryOfAProfile);
}

HostProfile HostProfile::measured_of(Alloc alloc, HostIdentity const& identity,
                                     View<AffinityMask const> groups) noexcept {
    return ProfileMakes::try_measured_of(alloc, identity, groups).expect(kNoMemoryOfAProfile);
}

ProfileTake<HostProfile> detail::ProfileMakes::try_defaults_of(Alloc alloc, Topology const& topology,
                                                               HostIdentity const& identity) noexcept {
    View<AffinityMask const> const l3 = topology.l3_groups();
    std::size_t const count = l3.size() == 0 ? 1 : l3.size();
    CRUCIBLE_TRY(groups, try_mint_heap_array(alloc, ElementCount{count}, AffinityMask{topology.online_cpus()}));
    std::size_t position = 0;
    for (AffinityMask const& group : l3) {
        groups.set(position, group);
        ++position;
    }
    CRUCIBLE_TRY(handoffs, try_mint_heap_array(alloc, ElementCount{count * count}, std::uint32_t{0}));
    for (std::size_t from = 0; from < count; ++from) {
        CpuIndex const from_cpu = groups.view().get(from).expect("a group of the count")->first().value_or(CpuIndex{0});
        for (std::size_t to = 0; to < count; ++to) {
            CpuIndex const to_cpu = groups.view().get(to).expect("a group of the count")->first().value_or(CpuIndex{0});
            handoffs.set(from * count + to, default_handoff(topology, from_cpu, to_cpu, from == to));
        }
    }
    HostProfile profile{ProfileOrigin::Defaults, identity, std::move(groups), std::move(handoffs)};
    profile.set_bandwidth(BandwidthScope::Core, kCoreBandwidth);
    profile.set_bandwidth(BandwidthScope::Die, kDieBandwidth);
    profile.set_bandwidth(BandwidthScope::Node, kNodeBandwidth);
    return profile;
}

ProfileTake<HostProfile> detail::ProfileMakes::try_measured_of(Alloc alloc, HostIdentity const& identity,
                                                               View<AffinityMask const> groups) noexcept {
    CRUCIBLE_FATAL_INVARIANT(groups.size() >= 1 && groups.size() <= kMostGroups);
    std::size_t const count = groups.size();
    CRUCIBLE_TRY(held, try_mint_heap_array(alloc, ElementCount{count}, AffinityMask{}));
    std::size_t position = 0;
    for (AffinityMask const& group : groups) {
        held.set(position, group);
        ++position;
    }
    CRUCIBLE_TRY(handoffs, try_mint_heap_array(alloc, ElementCount{count * count}, std::uint32_t{0}));
    return HostProfile{ProfileOrigin::Measured, identity, std::move(held), std::move(handoffs)};
}

Option<ProfileGroup> HostProfile::group_of(CpuIndex cpu) const noexcept {
    std::uint16_t position = 0;
    for (AffinityMask const& group : groups_.view()) {
        if (group.holds(cpu)) return Option<ProfileGroup>::some(ProfileGroup{position});
        ++position;
    }
    return none;
}

std::size_t HostProfile::cell_(ProfileGroup from, ProfileGroup to) const noexcept {
    std::size_t const count = groups_.size();
    CRUCIBLE_FATAL_INVARIANT(from.raw() < count && to.raw() < count);
    return std::size_t{from.raw()} * count + to.raw();
}

Nanoseconds HostProfile::handoff(ProfileGroup from, ProfileGroup to) const noexcept {
    return Nanoseconds{*handoff_ns_.view().get(cell_(from, to)).expect("a cell of the matrix")};
}

void HostProfile::set_handoff(ProfileGroup from, ProfileGroup to, Nanoseconds latency) noexcept {
    handoff_ns_.set(cell_(from, to), latency.raw());
}

StreamBandwidth HostProfile::bandwidth(BandwidthScope scope) const noexcept {
    return bandwidth_.at(
        Index<bandwidth_scope_count>::check(static_cast<std::size_t>(scope)).expect("a scope of the enumeration"));
}

void HostProfile::set_bandwidth(BandwidthScope scope, StreamBandwidth bandwidth) noexcept {
    bandwidth_.set(
        Index<bandwidth_scope_count>::check(static_cast<std::size_t>(scope)).expect("a scope of the enumeration"),
        bandwidth);
}

RateLadder HostProfile::ladder(LadderKind kind) const noexcept {
    return ladders_.at(
        Index<ladder_kind_count>::check(static_cast<std::size_t>(kind)).expect("a kind of the enumeration"));
}

void HostProfile::set_ladder(LadderKind kind, RateLadder const& ladder) noexcept {
    CRUCIBLE_FATAL_INVARIANT(ladder.points <= ladder_most_points);
    ladders_.set(Index<ladder_kind_count>::check(static_cast<std::size_t>(kind)).expect("a kind of the enumeration"),
                 ladder);
}

std::size_t HostProfile::keep_faster_ladders(HostProfile const& kept) noexcept {
    if (kept.origin() != ProfileOrigin::Measured) return 0;
    std::size_t taken = 0;
    for (Index<ladder_kind_count> const at : IndexRange<ladder_kind_count>{}) {
        RateLadder ladder = ladders_.at(at);
        RateLadder const& kept_ladder = kept.ladders_.at(at);
        if (kept_ladder.points != ladder.points || kept_ladder.cache_points != ladder.cache_points) continue;
        for (std::size_t point = 0; point < ladder.points; ++point) {
            if (kept_ladder.raw_at(point) <= ladder.raw_at(point)) continue;
            ladder.set_raw(point, kept_ladder.raw_at(point));
            ++taken;
        }
        ladders_.set(at, ladder);
    }
    FixedList<HostLoad, calibration_loads_most> const own = calibration_loads_;
    calibration_loads_ = kept.calibration_loads_;
    for (HostLoad const load : own) {
        add_calibration_load(load);
    }
    return taken;
}

void HostProfile::add_calibration_load(HostLoad load) noexcept {
    CRUCIBLE_FATAL_INVARIANT(load.raw() <= host_load_most);
    if (calibration_loads_.size() == calibration_loads_most) {
        static_cast<void>(calibration_loads_.remove(index<0>()).expect("a full list holds its oldest load"));
    }
    static_cast<void>(calibration_loads_.append(load).expect("the list has room for one load more"));
}

Option<Millicycles> HostProfile::load_to_use() const noexcept {
    if (load_to_use_mc_ == 0) return none;
    return Option<Millicycles>::some(Millicycles{load_to_use_mc_});
}

void HostProfile::set_load_to_use(Millicycles latency) noexcept {
    CRUCIBLE_FATAL_INVARIANT(latency.raw() > 0);
    load_to_use_mc_ = latency.raw();
}

Option<Nanoseconds> HostProfile::wait_turn(WaitArm arm) const noexcept {
    std::uint32_t const cost =
        wait_ns_.at(Index<wait_arm_count>::check(static_cast<std::size_t>(arm)).expect("an arm of the enumeration"));
    if (cost == 0) return none;
    return Option<Nanoseconds>::some(Nanoseconds{cost});
}

void HostProfile::set_wait_turn(WaitArm arm, Nanoseconds cost) noexcept {
    CRUCIBLE_FATAL_INVARIANT(cost.raw() > 0);
    wait_ns_.set(Index<wait_arm_count>::check(static_cast<std::size_t>(arm)).expect("an arm of the enumeration"),
                 cost.raw());
}

Option<Nanoseconds> HostProfile::futex_wake() const noexcept {
    if (futex_wake_ns_ == 0) return none;
    return Option<Nanoseconds>::some(Nanoseconds{futex_wake_ns_});
}

void HostProfile::set_futex_wake(Nanoseconds latency) noexcept {
    CRUCIBLE_FATAL_INVARIANT(latency.raw() > 0);
    futex_wake_ns_ = latency.raw();
}

void HostProfile::set_interference_bytes(std::uint32_t bytes) noexcept {
    CRUCIBLE_FATAL_INVARIANT(bytes == 64 || bytes == 128);
    interference_ = bytes;
}

Option<Megahertz> HostProfile::clock_under_load() const noexcept {
    if (clock_mhz_ == 0) return none;
    return Option<Megahertz>::some(Megahertz{clock_mhz_});
}

void HostProfile::set_clock_under_load(Megahertz clock) noexcept {
    CRUCIBLE_FATAL_INVARIANT(clock.raw() > 0);
    clock_mhz_ = clock.raw();
}

Result<base_core::HeapText, Full<char>> format_host_profile(Alloc alloc, HostProfile const& profile) noexcept {
    ProfileWriter out{.alloc = alloc};
    HostIdentity const identity = profile.identity();
    FixedText<24> facts{};
    static_cast<void>(format(facts, "{}", base_core::Hex<16>{identity.facts}).expect("a fold fits 24 characters"));
    out.add(kHeader);
    out.add(TextView{"\nhost-facts "});
    out.add(facts.view());
    out.add(TextView{"\nhost-kernel "});
    out.add(identity.kernel.view());
    out.add(TextView{"\nhost-model "});
    out.add(identity.model.view());
    out.add(TextView{"\ngroups "});
    std::size_t const count = profile.groups().size();
    out.add_number(count);
    std::size_t position = 0;
    for (AffinityMask const& group : profile.groups()) {
        out.add(TextView{"\ngroup "});
        out.add_number(position);
        out.add(TextView{" "});
        out.add_cpus(group);
        ++position;
    }
    for (std::uint16_t from = 0; from < count; ++from) {
        out.add(TextView{"\nhandoff "});
        out.add_number(from);
        for (std::uint16_t to = 0; to < count; ++to) {
            out.add(TextView{" "});
            out.add_number(profile.handoff(ProfileGroup{from}, ProfileGroup{to}).raw());
        }
    }
    std::size_t scope = 0;
    for (TextView const name : kScopeNames) {
        StreamBandwidth const bandwidth = profile.bandwidth(static_cast<BandwidthScope>(scope));
        out.add(TextView{"\nbandwidth "});
        out.add(name);
        out.add(TextView{" "});
        out.add_number(bandwidth.threads.raw());
        out.add(TextView{" "});
        out.add_number(bandwidth.read.raw());
        out.add(TextView{" "});
        out.add_number(bandwidth.write.raw());
        out.add(TextView{" "});
        out.add_number(bandwidth.copy.raw());
        out.add(TextView{" "});
        out.add_number(bandwidth.write_past_caches.raw());
        out.add(TextView{" "});
        out.add_number(bandwidth.copy_past_caches.raw());
        ++scope;
    }
    std::size_t ladder_kind = 0;
    for (TextView const name : kLadderNames) {
        RateLadder const ladder = profile.ladder(static_cast<LadderKind>(ladder_kind));
        out.add(TextView{"\nladder "});
        out.add(name);
        out.add(TextView{" "});
        out.add_number(ladder.points);
        out.add(TextView{" "});
        out.add_number(ladder.cache_points);
        for (std::size_t point = 0; point < ladder.points; ++point) {
            out.add(TextView{" "});
            out.add_number(ladder.raw_at(point));
        }
        ++ladder_kind;
    }
    out.add(TextView{"\ncalibration-loads "});
    out.add_number(profile.calibration_loads().size());
    for (HostLoad const load : profile.calibration_loads()) {
        out.add(TextView{" "});
        out.add_number(load.raw());
    }
    for (Millicycles const latency : profile.load_to_use()) {
        out.add(TextView{"\nload-to-use "});
        out.add_number(latency.raw());
    }
    std::size_t arm = 0;
    for (TextView const name : kArmNames) {
        for (Nanoseconds const cost : profile.wait_turn(static_cast<WaitArm>(arm))) {
            out.add(TextView{"\nwait "});
            out.add(name);
            out.add(TextView{" "});
            out.add_number(cost.raw());
        }
        ++arm;
    }
    for (Nanoseconds const latency : profile.futex_wake()) {
        out.add(TextView{"\nfutex-wake "});
        out.add_number(latency.raw());
    }
    out.add(TextView{"\ninterference "});
    out.add_number(profile.interference_bytes());
    for (Megahertz const clock : profile.clock_under_load()) {
        out.add(TextView{"\nclock "});
        out.add_number(clock.raw());
    }
    for (MeasuredTrust const& trust : profile.trust()) {
        out.add(TextView{"\ncovered "});
        out.add_cpus(trust.covered);
        for (TopologyLevel const level : kLevels) {
            out.add(TextView{"\ntrust "});
            out.add(level_name(level));
            out.add(TextView{" "});
            out.add(confidence_name(trust.levels.confidence(level)));
        }
    }
    out.add(TextView{"\nend\n"});
    if (out.is_full) return err(Full<char>{});
    return base_core::freeze(std::move(out.text));
}

namespace {

// Reads one line of the identity into the state.  The identity lines come
// before each other line, so a text of another identity stops the parse
// before a measure.
void read_identity_line(ParseState& state, Split const& split) noexcept {
    if (split.head == TextView{"host-facts"}) {
        state.facts = base_core::parse_hex<std::uint64_t>(split.tail).value_or(0);
        state.is_malformed = state.is_malformed || split.tail.size() != 16;
    } else if (split.head == TextView{"host-kernel"}) {
        state.kernel = identity_text_of(split.tail);
    } else if (split.head == TextView{"host-model"}) {
        state.model = identity_text_of(split.tail);
    } else {
        state.is_malformed = true;
    }
}

// Reads the row of the handoffs of one group into the profile.
void read_handoff_row(ParseState& state, HostProfile& profile, TextView tail) noexcept {
    ParsedNumber row = number_of(tail);
    if (state.rows_read >= state.group_count || row.value != Option<std::uint64_t>::some(state.rows_read)) {
        state.is_malformed = true;
        return;
    }
    // The count of the groups is at most kMostGroups, so each position fits
    // 16 bits.
    ProfileGroup const from{base_core::wrapping_narrow<std::uint16_t>(state.rows_read)};
    for (std::size_t to = 0; to < state.group_count; ++to) {
        ParsedNumber const cell = number_of(row.tail);
        Option<std::uint32_t> const latency = small_number(cell.value, std::uint64_t{1} << 32);
        if (latency.is_none()) {
            state.is_malformed = true;
            return;
        }
        profile.set_handoff(from, ProfileGroup{base_core::wrapping_narrow<std::uint16_t>(to)},
                            Nanoseconds{Option<std::uint32_t>{latency}.value_or(0)});
        row.tail = cell.tail;
    }
    state.is_malformed = state.is_malformed || row.tail.size() != 0;
    ++state.rows_read;
}

// Reads a ladder line into the profile: the access pattern, the count of
// its points, the count of its cache points, and one rate for each point in
// the unit of the point.  A count past ladder_most_points, more cache points
// than points, a rate that is missing, and a number after the last rate are
// malformed.  Complexity: linear in the points.
void read_ladder_line(ParseState& state, HostProfile& profile, TextView tail) noexcept {
    Split const kind = split_word(tail);
    Option<std::size_t> const position = position_of(kLadderNames, kind.head);
    ParsedNumber const count = number_of(kind.tail);
    Option<std::uint32_t> const points = small_number(count.value, std::uint64_t{ladder_most_points} + 1);
    ParsedNumber cached = number_of(count.tail);
    std::uint32_t const point_count = Option<std::uint32_t>{points}.value_or(0);
    Option<std::uint32_t> const cache_points = small_number(cached.value, std::uint64_t{point_count} + 1);
    if (position.is_none() || points.is_none() || cache_points.is_none()) {
        state.is_malformed = true;
        return;
    }
    RateLadder ladder{.points = point_count, .cache_points = Option<std::uint32_t>{cache_points}.value_or(0)};
    for (std::size_t point = 0; point < ladder.points; ++point) {
        ParsedNumber const cell = number_of(cached.tail);
        Option<std::uint32_t> const rate = small_number(cell.value, std::uint64_t{1} << 32);
        if (rate.is_none()) {
            state.is_malformed = true;
            return;
        }
        ladder.set_raw(point, Option<std::uint32_t>{rate}.value_or(0));
        cached.tail = cell.tail;
    }
    if (cached.tail.size() != 0) {
        state.is_malformed = true;
        return;
    }
    profile.set_ladder(static_cast<LadderKind>(Option<std::size_t>{position}.value_or(0)), ladder);
}

// Reads the line of the calibration loads into the profile: the count of the
// loads, and one load for each calibration.  A second such line, a count
// past calibration_loads_most, a load past host_load_most, a load that is
// missing, and a number after the last load are malformed.  Complexity:
// linear in the loads.
void read_loads_line(ParseState& state, HostProfile& profile, TextView tail) noexcept {
    ParsedNumber cell = number_of(tail);
    Option<std::uint32_t> const count = small_number(cell.value, std::uint64_t{calibration_loads_most} + 1);
    if (state.has_loads || count.is_none()) {
        state.is_malformed = true;
        return;
    }
    state.has_loads = true;
    for (std::uint32_t position = 0; position < Option<std::uint32_t>{count}.value_or(0); ++position) {
        cell = number_of(cell.tail);
        Option<std::uint32_t> const load = small_number(cell.value, std::uint64_t{host_load_most} + 1);
        if (load.is_none()) {
            state.is_malformed = true;
            return;
        }
        // The limit of small_number fits 16 bits.
        profile.add_calibration_load(
            HostLoad{base_core::wrapping_narrow<std::uint16_t>(Option<std::uint32_t>{load}.value_or(0))});
    }
    state.is_malformed = state.is_malformed || cell.tail.size() != 0;
}

// Reads one line of a measure into the profile.
void read_measure_line(ParseState& state, HostProfile& profile, Split const& split) noexcept {
    if (split.head == TextView{"handoff"}) {
        read_handoff_row(state, profile, split.tail);
    } else if (split.head == TextView{"bandwidth"}) {
        Split const scope = split_word(split.tail);
        ParsedNumber const thread = number_of(scope.tail);
        ParsedNumber const read = number_of(thread.tail);
        ParsedNumber const write = number_of(read.tail);
        ParsedNumber const copy = number_of(write.tail);
        ParsedNumber const write_past = number_of(copy.tail);
        ParsedNumber const copy_past = number_of(write_past.tail);
        Option<std::size_t> const position = position_of(kScopeNames, scope.head);
        Option<std::uint32_t> const threads = small_number(thread.value, std::uint64_t{1} << 32);
        Option<std::uint32_t> const reads = small_number(read.value, std::uint64_t{1} << 32);
        Option<std::uint32_t> const writes = small_number(write.value, std::uint64_t{1} << 32);
        Option<std::uint32_t> const copies = small_number(copy.value, std::uint64_t{1} << 32);
        Option<std::uint32_t> const writes_past = small_number(write_past.value, std::uint64_t{1} << 32);
        Option<std::uint32_t> const copies_past = small_number(copy_past.value, std::uint64_t{1} << 32);
        if (position.is_none() || threads.is_none() || reads.is_none() || writes.is_none() || copies.is_none()
            || writes_past.is_none() || copies_past.is_none() || copy_past.tail.size() != 0) {
            state.is_malformed = true;
            return;
        }
        profile.set_bandwidth(
            static_cast<BandwidthScope>(Option<std::size_t>{position}.value_or(0)),
            StreamBandwidth{.threads = StreamThreads{Option<std::uint32_t>{threads}.value_or(0)},
                            .read = MegabytesPerSecond{Option<std::uint32_t>{reads}.value_or(0)},
                            .write = MegabytesPerSecond{Option<std::uint32_t>{writes}.value_or(0)},
                            .copy = MegabytesPerSecond{Option<std::uint32_t>{copies}.value_or(0)},
                            .write_past_caches = MegabytesPerSecond{Option<std::uint32_t>{writes_past}.value_or(0)},
                            .copy_past_caches = MegabytesPerSecond{Option<std::uint32_t>{copies_past}.value_or(0)}});
    } else if (split.head == TextView{"wait"}) {
        Split const arm = split_word(split.tail);
        Option<std::size_t> const position = position_of(kArmNames, arm.head);
        Option<std::uint32_t> const cost = small_number(base_core::parse<std::uint64_t>(arm.tail).ok(), 1ULL << 32);
        if (position.is_none() || cost.is_none() || cost == Option<std::uint32_t>::some(std::uint32_t{0})) {
            state.is_malformed = true;
            return;
        }
        profile.set_wait_turn(static_cast<WaitArm>(Option<std::size_t>{position}.value_or(0)),
                              Nanoseconds{Option<std::uint32_t>{cost}.value_or(1)});
    } else if (split.head == TextView{"ladder"}) {
        read_ladder_line(state, profile, split.tail);
    } else if (split.head == TextView{"calibration-loads"}) {
        read_loads_line(state, profile, split.tail);
    } else if (split.head == TextView{"load-to-use"}) {
        Option<std::uint32_t> const latency =
            small_number(base_core::parse<std::uint64_t>(split.tail).ok(), 1ULL << 32);
        if (latency.is_none() || latency == Option<std::uint32_t>::some(std::uint32_t{0})) {
            state.is_malformed = true;
            return;
        }
        profile.set_load_to_use(Millicycles{Option<std::uint32_t>{latency}.value_or(1)});
    } else if (split.head == TextView{"futex-wake"}) {
        Option<std::uint32_t> const latency =
            small_number(base_core::parse<std::uint64_t>(split.tail).ok(), 1ULL << 32);
        if (latency.is_none() || latency == Option<std::uint32_t>::some(std::uint32_t{0})) {
            state.is_malformed = true;
            return;
        }
        profile.set_futex_wake(Nanoseconds{Option<std::uint32_t>{latency}.value_or(1)});
    } else if (split.head == TextView{"interference"}) {
        Option<std::uint32_t> const bytes = small_number(base_core::parse<std::uint64_t>(split.tail).ok(), 1ULL << 32);
        bool const is_size = bytes == Option<std::uint32_t>::some(std::uint32_t{64})
                          || bytes == Option<std::uint32_t>::some(std::uint32_t{128});
        if (!is_size) {
            state.is_malformed = true;
            return;
        }
        profile.set_interference_bytes(Option<std::uint32_t>{bytes}.value_or(128));
    } else if (split.head == TextView{"clock"}) {
        Option<std::uint32_t> const clock = small_number(base_core::parse<std::uint64_t>(split.tail).ok(), 1ULL << 32);
        if (clock.is_none() || clock == Option<std::uint32_t>::some(std::uint32_t{0})) {
            state.is_malformed = true;
            return;
        }
        profile.set_clock_under_load(Megahertz{Option<std::uint32_t>{clock}.value_or(1)});
    } else if (split.head == TextView{"covered"}) {
        Option<AffinityMask> const cpus = parse_cpu_list(split.tail).ok();
        if (state.covered.is_some() || cpus.is_none() || cpus == Option<AffinityMask>::some(AffinityMask{})) {
            state.is_malformed = true;
            return;
        }
        state.covered = cpus;
    } else if (split.head == TextView{"trust"}) {
        Split const level = split_word(split.tail);
        Option<std::size_t> const at = position_of(kLevelNames, level.head);
        Option<std::size_t> const confidence = position_of(kConfidenceNames, level.tail);
        if (at.is_none() || confidence.is_none()) {
            state.is_malformed = true;
            return;
        }
        LevelTrust const before =
            Option<LevelTrust>{state.levels}.value_or(LevelTrust::of_declaration(SmtDeclaration::trusted));
        state.levels = Option<LevelTrust>::some(
            before.with(static_cast<TopologyLevel>(Option<std::size_t>{at}.value_or(0)),
                        static_cast<LevelConfidence>(Option<std::size_t>{confidence}.value_or(0))));
    } else if (split.head == TextView{"end"}) {
        state.is_end = true;
    } else {
        state.is_malformed = true;
    }
}

// The answer of the parse for a text that is no profile of the identity.
[[nodiscard]] Option<HostProfile> no_profile() noexcept { return none; }

}  // namespace

Option<HostProfile> parse_host_profile(Alloc alloc, TextView text, HostIdentity const& identity) noexcept {
    return try_parse_host_profile(alloc, text, identity).expect(kNoMemoryOfAProfile);
}

ProfileTake<Option<HostProfile>> try_parse_host_profile(Alloc alloc, TextView text,
                                                        HostIdentity const& identity) noexcept {
    ParseState state{};
    LineReader lines{text};
    // The header and the identity.
    for (TextView const header : lines.next()) {
        state.is_header = header == kHeader;
    }
    if (!state.is_header) return no_profile();
    Option<TextView> line = lines.next();
    while (line.is_some()) {
        Split const split = split_word(Option<TextView>{line}.value_or(TextView{}));
        if (split.head == TextView{"groups"}) break;
        read_identity_line(state, split);
        if (state.is_malformed) return no_profile();
        line = lines.next();
    }
    HostIdentity const read{.facts = state.facts, .kernel = state.kernel, .model = state.model};
    if (read != identity || line.is_none()) return no_profile();

    // The count of the groups, and the groups.
    Split const count_line = split_word(Option<TextView>{line}.value_or(TextView{}));
    Option<std::uint32_t> const count =
        small_number(base_core::parse<std::uint64_t>(count_line.tail).ok(), kMostGroups + 1);
    if (count.is_none() || count == Option<std::uint32_t>::some(std::uint32_t{0})) return no_profile();
    state.group_count = Option<std::uint32_t>{count}.value_or(1);
    CRUCIBLE_TRY(groups, try_mint_heap_array(alloc, ElementCount{state.group_count}, AffinityMask{}));
    for (std::size_t position = 0; position < state.group_count; ++position) {
        Option<TextView> const group_line = lines.next();
        if (group_line.is_none()) return no_profile();
        Split const split = split_word(Option<TextView>{group_line}.value_or(TextView{}));
        ParsedNumber const index = number_of(split.tail);
        bool const is_group =
            split.head == TextView{"group"} && index.value == Option<std::uint64_t>::some(std::uint64_t{position});
        if (!is_group) return no_profile();
        Option<AffinityMask> const cpus = parse_cpu_list(index.tail).ok();
        if (cpus.is_none() || cpus == Option<AffinityMask>::some(AffinityMask{})) return no_profile();
        groups.set(position, Option<AffinityMask>{cpus}.value_or(AffinityMask{}));
    }
    CRUCIBLE_TRY(profile, ProfileMakes::try_measured_of(alloc, identity, groups.view()));

    // The measures, up to the end line.
    for (line = lines.next(); line.is_some() && !state.is_end && !state.is_malformed; line = lines.next()) {
        read_measure_line(state, profile, split_word(Option<TextView>{line}.value_or(TextView{})));
    }
    bool const is_whole = state.is_end && !state.is_malformed && state.has_loads && state.rows_read == state.group_count
                       && (line.is_none() || Option<TextView>{line}.value_or(TextView{}).size() == 0);
    // A trust speaks only for the CPUs that it names, so a trust with no
    // covered CPUs, and covered CPUs with no trust, refuse the text.
    if (!is_whole || state.levels.is_some() != state.covered.is_some()) return no_profile();
    for (LevelTrust const levels : state.levels) {
        profile.set_trust(
            MeasuredTrust{.levels = levels, .covered = Option<AffinityMask>{state.covered}.value_or(AffinityMask{})});
    }
    return Option<HostProfile>::some(std::move(profile));
}

HostProfile load_host_profile(::foundation::effects::cap::IO io, ::foundation::effects::cap::Block block, Alloc alloc,
                              ::foundation::os::AbsoluteCText path, Topology const& topology,
                              HostIdentity const& identity) noexcept {
    return try_load_host_profile(io, block, alloc, path, topology, identity).expect(kNoMemoryOfAProfile);
}

ProfileTake<HostProfile> try_load_host_profile(::foundation::effects::cap::IO io,
                                               ::foundation::effects::cap::Block block, Alloc alloc,
                                               ::foundation::os::AbsoluteCText path, Topology const& topology,
                                               HostIdentity const& identity) noexcept {
    using FileText = FixedText<host_profile_capacity>;
    CRUCIBLE_TRY(text, base_core::try_mint_box_built<FileText>(alloc, []() noexcept { return FileText{}; }));
    if (::foundation::os::read_file(io, block, path, *text).is_err() || text->size() == host_profile_capacity) {
        return ProfileMakes::try_defaults_of(alloc, topology, identity);
    }
    CRUCIBLE_TRY(parsed, try_parse_host_profile(alloc, text->view(), identity));
    return std::move(parsed).match(
        [](HostProfile measured) noexcept -> ProfileTake<HostProfile> { return measured; },
        [&alloc, &topology, &identity]() noexcept { return ProfileMakes::try_defaults_of(alloc, topology, identity); });
}

FixedText<32> profile_file_name(HostIdentity const& identity) noexcept {
    std::uint64_t state = fold(identity.facts, identity.kernel.size());
    for (char const character : identity.kernel.view()) {
        state = fold(state, base_core::bit_cast<std::uint8_t>(character));
    }
    state = fold(state, identity.model.size());
    for (char const character : identity.model.view()) {
        state = fold(state, base_core::bit_cast<std::uint8_t>(character));
    }
    FixedText<32> name{};
    static_cast<void>(format(name, "host-{}.profile", base_core::Hex<16>{state}).expect("a name fits 32 characters"));
    return name;
}

LevelConfidence group_confidence_of(HostProfile const& profile) noexcept {
    std::size_t const count = profile.groups().size();
    if (count < 2) return LevelConfidence::declared;
    bool has_inside = false;
    for (std::size_t from = 0; from < count; ++from) {
        ProfileGroup const own{base_core::wrapping_narrow<std::uint16_t>(from)};
        std::uint64_t const inside = profile.handoff(own, own).raw();
        // A group of one core has no handoff inside, so it cannot tell.
        if (inside == 0) continue;
        has_inside = true;
        for (std::size_t to = 0; to < count; ++to) {
            ProfileGroup const other{base_core::wrapping_narrow<std::uint16_t>(to)};
            if (to != from && inside * 4 >= std::uint64_t{profile.handoff(own, other).raw()} * 3) {
                return LevelConfidence::contradicted;
            }
        }
    }
    return has_inside ? LevelConfidence::measured : LevelConfidence::declared;
}

FixedText<64> read_kernel_release(::foundation::effects::cap::IO io, ::foundation::effects::cap::Block block) noexcept {
    FixedText<64> text{};
    if (::foundation::os::read_file(io, block, "/proc/sys/kernel/osrelease", text).is_err()) {
        text.append(TextView{"unknown"}).expect("a word fits 64 characters");
    }
    return text;
}

HostProfile load_host_profile_in(::foundation::effects::cap::IO io, ::foundation::effects::cap::Block block,
                                 Alloc alloc, Topology const& topology,
                                 Option<ProfileDirectory> const& directory) noexcept {
    return try_load_host_profile_in(io, block, alloc, topology, directory).expect(kNoMemoryOfAProfile);
}

ProfileTake<HostProfile> try_load_host_profile_in(::foundation::effects::cap::IO io,
                                                  ::foundation::effects::cap::Block block, Alloc alloc,
                                                  Topology const& topology,
                                                  Option<ProfileDirectory> const& directory) noexcept {
    FixedText<64> const kernel = read_kernel_release(io, block);
    HostIdentity const identity = host_identity_of(topology, kernel.view());
    auto const defaults = [&alloc, &topology, &identity]() noexcept {
        return ProfileMakes::try_defaults_of(alloc, topology, identity);
    };
    return directory.match(
        [&io, &block, &alloc, &topology, &identity, &defaults](ProfileDirectory const& named) noexcept {
            // The directory loses its trailing slashes, so "/" joins the
            // name as "/host-...".  A path that does not fit kPathBytes with
            // the name reads no file.
            TextView kept = named.c_text().view();
            while (kept.size() > 0 && base_core::ends_with(kept, "/")) {
                kept = kept.prefix_up_to(kept.size() - 1);
            }
            FixedText<32> const name = profile_file_name(identity);
            ProfileDirectory path{};
            bool const is_built =
                path.append(kept).is_ok() && path.append(TextView{"/"}).is_ok() && path.append(name.view()).is_ok();
            if (!is_built) return defaults();
            return ::foundation::os::mint_absolute_path_text(path).match(
                [&io, &block, &alloc, &topology, &identity](auto absolute) noexcept {
                    return try_load_host_profile(io, block, alloc, absolute.c_text(), topology, identity);
                },
                [&defaults](::foundation::os::Errno) noexcept { return defaults(); });
        },
        defaults);
}

}  // namespace fixy::topology
