// The host profile of fixy/os/HostProfile.h: the defaults of the facts of a
// planted tree, the round trip of a measured profile through its text, the
// refusal of a text of another identity, of version 6 or of a cut text, the
// load of a kept file, the identity of a host, which moves with each fact,
// the trust of a profile, the fold of the ladders of a kept profile, the L3
// group level of a matrix, and the load of a profile in the directory of a
// caller.  Each file lives in a temporary tree,
// and no case reads the cache of the machine.

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/HostProfile.h>
#include <fixy/os/Topology.h>
#include <foundation/os/PathText.h>

#include "shape_tree.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using namespace ::fixy::topology;
using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::algebra::lattices::CpuIndex;
using shape_tree::kTest;
using shape_tree::mask;
using shape_tree::PlantText;
using shape_tree::probe;
using shape_tree::ShapeTree;

// Two packages of two L3 groups of two cores, each L3 group a die, and one
// node for each package at the distance 32.  The L3 size of the first group is
// the size given.
void plant_two_nodes(ShapeTree const& tree, ::fixy::TextView first_l3) {
    for (std::uint32_t cpu = 0; cpu < 8; ++cpu) {
        PlantText const self = ShapeTree::number(cpu);
        std::uint32_t const first = cpu - cpu % 2;
        PlantText const group = ShapeTree::range(first, first + 1);
        tree.cpu(cpu, cpu / 4, cpu % 4, self.view());
        tree.cache(cpu, 0, 1, "Data", "32K", self.view());
        tree.cache(cpu, 3, 3, "Unified", cpu < 2 ? first_l3 : ::fixy::TextView{"32768K"}, group.view());
        tree.topology_file(cpu, "die_cpus_list", group.view());
    }
    tree.node(0, "0-3", "10 32");
    tree.node(1, "4-7", "32 10");
}

[[nodiscard]] ProfileGroup group(std::uint16_t position) { return ProfileGroup{position}; }

// The defaults follow the facts: 60 ns in one group, 200 ns across the dies of
// one node, and 200 ns times the distance over 10 across nodes.
void test_defaults_follow_the_facts() {
    ShapeTree const tree{};
    plant_two_nodes(tree, "32768K");
    Topology const topo = probe(tree);
    HostIdentity const identity = host_identity_of(topo, "6.17.0");
    HostProfile const profile = HostProfile::defaults_of(kTest.cap().alloc, topo, identity);
    CRUCIBLE_TEST_ASSERT(kTest, profile.origin() == ProfileOrigin::Defaults && profile.groups().size() == 4);
    CRUCIBLE_TEST_ASSERT(kTest, profile.handoff(group(1), group(1)) == Nanoseconds{60});
    CRUCIBLE_TEST_ASSERT(kTest, profile.handoff(group(0), group(1)) == Nanoseconds{200});
    CRUCIBLE_TEST_ASSERT(kTest, profile.handoff(group(0), group(3)) == Nanoseconds{640});
    CRUCIBLE_TEST_ASSERT(
        kTest, profile.group_of(CpuIndex{5}).is_some_and([](ProfileGroup held) { return held == ProfileGroup{2}; }));
    CRUCIBLE_TEST_ASSERT(kTest, profile.interference_bytes() == HostProfile::kDefaultInterference);
    CRUCIBLE_TEST_ASSERT(kTest, profile.futex_wake().is_none());
    CRUCIBLE_TEST_ASSERT(kTest, profile.wait_turn(WaitArm::Pause).is_none() && profile.clock_under_load().is_none());
    CRUCIBLE_TEST_ASSERT(kTest, profile.bandwidth(BandwidthScope::Node).read == MegabytesPerSecond{60000});
    ::fixy::check::pass(kTest, "  the defaults of a profile follow the groups, the dies and the nodes of the facts\n");
}

// A measured profile of two groups, with each optional measure.
[[nodiscard]] HostProfile measured_profile(HostIdentity const& identity) {
    ::fixy::FixedArray<AffinityMask, 2> const groups{mask("0-7"), mask("8-15,20")};
    HostProfile profile = HostProfile::measured_of(kTest.cap().alloc, identity, groups.view());
    profile.set_handoff(group(0), group(0), Nanoseconds{41});
    profile.set_handoff(group(0), group(1), Nanoseconds{182});
    profile.set_handoff(group(1), group(0), Nanoseconds{185});
    profile.set_handoff(group(1), group(1), Nanoseconds{40});
    profile.set_bandwidth(BandwidthScope::Core, StreamBandwidth{StreamThreads{1}, MegabytesPerSecond{20000},
                                                                MegabytesPerSecond{15000}, MegabytesPerSecond{12000},
                                                                MegabytesPerSecond{18000}, MegabytesPerSecond{11000}});
    profile.set_bandwidth(BandwidthScope::Node, StreamBandwidth{StreamThreads{32}, MegabytesPerSecond{300000},
                                                                MegabytesPerSecond{1}, MegabytesPerSecond{180000},
                                                                MegabytesPerSecond{2}, MegabytesPerSecond{170000}});
    RateLadder reads{.points = 3, .cache_points = 2};
    reads.set_cache_rate(0, BytesPerKilocycle{62700});
    reads.set_cache_rate(1, BytesPerKilocycle{32000});
    reads.set_memory_rate(2, MegabytesPerSecond{58831});
    profile.set_ladder(LadderKind::TwoReads, reads);
    RateLadder fills{.points = 2, .cache_points = 2};
    fills.set_cache_rate(0, BytesPerKilocycle{31700});
    fills.set_cache_rate(1, BytesPerKilocycle{25900});
    profile.set_ladder(LadderKind::Fill, fills);
    profile.add_calibration_load(HostLoad{591});
    profile.add_calibration_load(HostLoad{43});
    profile.set_load_to_use(Millicycles{4000});
    profile.set_wait_turn(WaitArm::Pause, Nanoseconds{31});
    profile.set_wait_turn(WaitArm::Mwaitx, Nanoseconds{900});
    profile.set_futex_wake(Nanoseconds{4200});
    profile.set_interference_bytes(64);
    profile.set_clock_under_load(Megahertz{2250});
    profile.set_trust(MeasuredTrust{.levels = LevelTrust::of_declaration(SmtDeclaration::trusted)
                                                  .with(TopologyLevel::sibling, LevelConfidence::contradicted)
                                                  .with(TopologyLevel::node, LevelConfidence::measured),
                                    .covered = mask("0-3")});
    return profile;
}

// True when two profiles hold the same groups and the same measures.
[[nodiscard]] bool is_same_profile(HostProfile const& left, HostProfile const& right) {
    if (left.identity() != right.identity() || left.origin() != right.origin()) return false;
    if (left.groups().size() != right.groups().size()) return false;
    std::uint16_t const count = ::fixy::narrow<std::uint16_t>(left.groups().size()).value_or(0);
    for (std::uint16_t from = 0; from < count; ++from) {
        if (*left.groups().get(from).expect("a group") != *right.groups().get(from).expect("a group")) return false;
        for (std::uint16_t to = 0; to < count; ++to) {
            if (left.handoff(group(from), group(to)) != right.handoff(group(from), group(to))) return false;
        }
    }
    constexpr ::fixy::FixedArray<BandwidthScope, 3> kScopes{BandwidthScope::Core, BandwidthScope::Die,
                                                            BandwidthScope::Node};
    constexpr ::fixy::FixedArray<WaitArm, 4> kArms{WaitArm::Pause, WaitArm::Mwaitx, WaitArm::Umwait, WaitArm::Wfe};
    constexpr ::fixy::FixedArray<LadderKind, 5> kLadders{LadderKind::TwoReads, LadderKind::Copy,
                                                         LadderKind::CopyPastCaches, LadderKind::Fill,
                                                         LadderKind::FillPastCaches};
    for (BandwidthScope const scope : kScopes) {
        if (left.bandwidth(scope) != right.bandwidth(scope)) return false;
    }
    for (LadderKind const kind : kLadders) {
        if (left.ladder(kind) != right.ladder(kind)) return false;
    }
    for (WaitArm const arm : kArms) {
        if (left.wait_turn(arm) != right.wait_turn(arm)) return false;
    }
    if (!::fixy::equal(left.calibration_loads(), right.calibration_loads())) return false;
    return left.futex_wake() == right.futex_wake() && left.load_to_use() == right.load_to_use()
        && left.interference_bytes() == right.interference_bytes()
        && left.clock_under_load() == right.clock_under_load() && left.trust() == right.trust();
}

// The identity of the round trip: a fixed fold, a kernel and a model.
[[nodiscard]] HostIdentity fixed_identity(::fixy::TextView kernel) {
    HostIdentity identity{.facts = 0x0123456789ABCDEFULL};
    identity.kernel.append(kernel).expect("a kernel fits an identity");
    identity.model.append(::fixy::TextView{"AMD EPYC 9754 128-Core Processor"}).expect("a model fits an identity");
    return identity;
}

// The text of a small profile.
using ProfileText = ::fixy::FixedText<4096>;

// The text with no line that starts with the prefix.  Complexity: linear in
// the text.
[[nodiscard]] ProfileText without_lines(::fixy::TextView text, ::fixy::TextView prefix) {
    ProfileText kept{};
    ::fixy::TextView rest = text;
    while (rest.size() != 0) {
        std::size_t const end = ::fixy::find(rest, '\n').value_or(rest.size() - 1) + 1;
        ::fixy::TextView const line = rest.prefix_up_to(end);
        if (!::fixy::starts_with(line, prefix)) kept.append(line).expect("a small profile fits 4096 characters");
        rest = rest.suffix_after(end);
    }
    return kept;
}

// The text with the line that starts with the prefix replaced by the line.
// Complexity: linear in the text.
[[nodiscard]] ProfileText with_line_replaced(::fixy::TextView text, ::fixy::TextView prefix, ::fixy::TextView line) {
    ProfileText kept{};
    ::fixy::TextView rest = text;
    while (rest.size() != 0) {
        std::size_t const end = ::fixy::find(rest, '\n').value_or(rest.size() - 1) + 1;
        ::fixy::TextView const current = rest.prefix_up_to(end);
        kept.append(::fixy::starts_with(current, prefix) ? line : current)
            .expect("a small profile fits 4096 characters");
        rest = rest.suffix_after(end);
    }
    return kept;
}

// A profile goes through its text with each measure and the count of the
// threads of each bandwidth, and a text of another identity, of another
// version, with a cut end, with a bandwidth line of no count or with an
// uncovered trust reads as no profile.
void test_round_trip_and_refusals() {
    HostIdentity const identity = fixed_identity("6.17.9-300.fc44.x86_64");
    HostProfile const profile = measured_profile(identity);
    ::foundation::core::HeapText const text =
        format_host_profile(kTest.cap().alloc, profile).expect("a profile of two groups fits its capacity");
    ::fixy::Option<HostProfile> const parsed = parse_host_profile(kTest.cap().alloc, text.view(), identity);
    CRUCIBLE_TEST_ASSERT(
        kTest, parsed.is_some_and([&profile](HostProfile const& read) { return is_same_profile(read, profile); }));
    CRUCIBLE_TEST_ASSERT(kTest, parse_host_profile(kTest.cap().alloc, text.view(), fixed_identity("6.18.0")).is_none());
    std::size_t const without_end = text.view().size() - 4;
    CRUCIBLE_TEST_ASSERT(
        kTest, parse_host_profile(kTest.cap().alloc, text.view().prefix_up_to(without_end), identity).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, parse_host_profile(kTest.cap().alloc, text.view().suffix_after(1), identity).is_none());
    // The text states the count of the threads of each bandwidth, and a
    // default has 0.
    CRUCIBLE_TEST_ASSERT(
        kTest,
        ::fixy::find(text.view(), ::fixy::TextView{"\nbandwidth core 1 20000 15000 12000 18000 11000\n"}).is_some()
            && ::fixy::find(text.view(), ::fixy::TextView{"\nbandwidth node 32 300000 1 180000 2 170000\n"}).is_some());
    CRUCIBLE_TEST_ASSERT(kTest, profile.bandwidth(BandwidthScope::Die).threads == StreamThreads{0});
    // The floor of each stream is the larger rate of its two forms.
    StreamBandwidth const core = profile.bandwidth(BandwidthScope::Core);
    CRUCIBLE_TEST_ASSERT(kTest, core.write_floor() == MegabytesPerSecond{18000}
                                    && core.copy_floor() == MegabytesPerSecond{12000});
    // A bandwidth line with no count, the line of version 2, reads as no
    // profile.
    ProfileText const uncounted =
        with_line_replaced(text.view(), "bandwidth core ", "bandwidth core 20000 15000 12000 18000 11000\n");
    CRUCIBLE_TEST_ASSERT(kTest, uncounted.size() + 2 == text.view().size());
    CRUCIBLE_TEST_ASSERT(kTest, parse_host_profile(kTest.cap().alloc, uncounted.view(), identity).is_none());
    // A bandwidth line with three rates, the line of version 4, reads as no
    // profile.
    ProfileText const plain_only =
        with_line_replaced(text.view(), "bandwidth core ", "bandwidth core 1 20000 15000 12000\n");
    CRUCIBLE_TEST_ASSERT(kTest, plain_only.size() + 12 == text.view().size());
    CRUCIBLE_TEST_ASSERT(kTest, parse_host_profile(kTest.cap().alloc, plain_only.view(), identity).is_none());
    // The text states each ladder with the count of its points, the count of
    // its cache points and its rates, and the latency, and a ladder with no
    // measure states 0 points.  A ladder line with a rate less than its count,
    // with a count past the most points, or with more cache points than
    // points reads as no profile.  The rate of a set takes the point of the
    // set rounded down to a power of two, the first point below it and the
    // last point past it.  A cache point gives its rate at the clock, and a
    // memory point gives its rate at each clock.
    CRUCIBLE_TEST_ASSERT(
        kTest, ::fixy::find(text.view(), ::fixy::TextView{"\nladder two-reads 3 2 62700 32000 58831\n"}).is_some()
                   && ::fixy::find(text.view(), ::fixy::TextView{"\nladder copy 0 0\n"}).is_some()
                   && ::fixy::find(text.view(), ::fixy::TextView{"\nladder fill 2 2 31700 25900\n"}).is_some()
                   && ::fixy::find(text.view(), ::fixy::TextView{"\nload-to-use 4000\n"}).is_some());
    ProfileText const cut_ladder =
        with_line_replaced(text.view(), "ladder two-reads ", "ladder two-reads 3 2 62700 32000\n");
    CRUCIBLE_TEST_ASSERT(kTest, cut_ladder.size() + 6 == text.view().size());
    CRUCIBLE_TEST_ASSERT(kTest, parse_host_profile(kTest.cap().alloc, cut_ladder.view(), identity).is_none());
    ProfileText const long_ladder = with_line_replaced(text.view(), "ladder copy ", "ladder copy 26 0\n");
    CRUCIBLE_TEST_ASSERT(kTest, long_ladder.size() == text.view().size() + 1);
    CRUCIBLE_TEST_ASSERT(kTest, parse_host_profile(kTest.cap().alloc, long_ladder.view(), identity).is_none());
    ProfileText const cached_ladder = with_line_replaced(text.view(), "ladder copy ", "ladder copy 0 1\n");
    CRUCIBLE_TEST_ASSERT(kTest, cached_ladder.size() == text.view().size());
    CRUCIBLE_TEST_ASSERT(kTest, parse_host_profile(kTest.cap().alloc, cached_ladder.view(), identity).is_none());
    RateLadder const reads = profile.ladder(LadderKind::TwoReads);
    Megahertz const clock{2000};
    CRUCIBLE_TEST_ASSERT(kTest, reads.rate_of_set(1, clock) == MegabytesPerSecond{125400}
                                    && reads.rate_of_set(8191, clock) == MegabytesPerSecond{125400}
                                    && reads.rate_of_set(8192, clock) == MegabytesPerSecond{64000}
                                    && reads.rate_of_set(16383, clock) == MegabytesPerSecond{64000}
                                    && reads.rate_of_set(8192, Megahertz{3000}) == MegabytesPerSecond{96000}
                                    && reads.rate_of_set(std::uint64_t{1} << 30, clock) == MegabytesPerSecond{58831}
                                    && reads.rate_of_set(std::uint64_t{1} << 30, Megahertz{3000})
                                           == MegabytesPerSecond{58831});
    // The text states the load of the host in each calibration.  A file with
    // no such line, with a load less than its count, with a load past the
    // most or with two such lines reads as no profile.
    CRUCIBLE_TEST_ASSERT(kTest,
                         ::fixy::find(text.view(), ::fixy::TextView{"\ncalibration-loads 2 591 43\n"}).is_some());
    ProfileText const unloaded = without_lines(text.view(), "calibration-loads ");
    CRUCIBLE_TEST_ASSERT(kTest, unloaded.size() < text.view().size());
    CRUCIBLE_TEST_ASSERT(kTest, parse_host_profile(kTest.cap().alloc, unloaded.view(), identity).is_none());
    constexpr ::fixy::FixedArray<::fixy::TextView, 4> kBadLoads{
        "calibration-loads 2 591\n", "calibration-loads 2 591 1001\n", "calibration-loads 1 591 43\n",
        "calibration-loads 1 591\ncalibration-loads 1 43\n"};
    for (::fixy::TextView const line : kBadLoads) {
        ProfileText const bad = with_line_replaced(text.view(), "calibration-loads ", line);
        CRUCIBLE_TEST_ASSERT(kTest, parse_host_profile(kTest.cap().alloc, bad.view(), identity).is_none());
    }
    ProfileText const quiet = with_line_replaced(text.view(), "calibration-loads ", "calibration-loads 1 1000\n");
    CRUCIBLE_TEST_ASSERT(kTest, parse_host_profile(kTest.cap().alloc, quiet.view(), identity).is_some());
    // A file of version 6, whose calibration left the stores of a sample in
    // flight, reads as no profile, so the load gives the defaults.
    ::foundation::core::Box<::fixy::FixedText<host_profile_capacity>> old =
        ::foundation::core::mint_box<::fixy::FixedText<host_profile_capacity>>(kTest.cap().alloc);
    old->append(::fixy::TextView{"crucible-host-profile 6"}).expect("a header fits the capacity");
    old->append(text.view().suffix_after(::fixy::TextView{"crucible-host-profile 7"}.size()))
        .expect("a profile of two groups fits its capacity");
    CRUCIBLE_TEST_ASSERT(kTest, old->view().size() == text.view().size());
    CRUCIBLE_TEST_ASSERT(kTest, parse_host_profile(kTest.cap().alloc, old->view(), identity).is_none());
    // A trust with no covered CPUs, and covered CPUs with no trust, read as
    // no profile, because a trust speaks only for the CPUs that it names.
    ProfileText const uncovered = without_lines(text.view(), "covered ");
    ProfileText const untrusted = without_lines(text.view(), "trust ");
    CRUCIBLE_TEST_ASSERT(kTest, uncovered.size() < text.view().size() && untrusted.size() < text.view().size());
    CRUCIBLE_TEST_ASSERT(kTest, parse_host_profile(kTest.cap().alloc, uncovered.view(), identity).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, parse_host_profile(kTest.cap().alloc, untrusted.view(), identity).is_none());
    ::fixy::check::pass(kTest, "  a profile goes through its text, and a stale, old, cut or uncovered text is none\n");
}

// The trust of a measured profile comes from its measure on the CPUs that it
// covered, and from the SMT declaration of the host on each other CPU and on
// each CPU of a profile with no measure.
void test_trust_of_a_profile() {
    HostProfile const measured = measured_profile(fixed_identity("6.17.9"));
    HostTrust const kept = trust_of(measured, SmtDeclaration::unconfirmed);
    ShapeTree const tree{};
    plant_two_nodes(tree, "32768K");
    Topology const topo = probe(tree);
    LevelTrust const inside = kept.trust_of_core(topo, CpuIndex{2});
    CRUCIBLE_TEST_ASSERT(kTest, inside.confidence(TopologyLevel::sibling) == LevelConfidence::contradicted);
    CRUCIBLE_TEST_ASSERT(kTest, inside.confidence(TopologyLevel::node) == LevelConfidence::measured);
    CRUCIBLE_TEST_ASSERT(kTest, kept.trust_of_core(topo, CpuIndex{5})
                                    == LevelTrust::of_declaration(SmtDeclaration::unconfirmed));
    HostProfile const defaults = HostProfile::defaults_of(kTest.cap().alloc, topo, host_identity_of(topo, "6.17.9"));
    CRUCIBLE_TEST_ASSERT(kTest, defaults.trust().is_none());
    CRUCIBLE_TEST_ASSERT(kTest, trust_of(defaults, SmtDeclaration::unconfirmed)
                                    == HostTrust::of_declaration(SmtDeclaration::unconfirmed));
    CRUCIBLE_TEST_ASSERT(kTest, trust_of(defaults, SmtDeclaration::trusted).trust_of_core(topo, CpuIndex{2})
                                    == LevelTrust::of_declaration(SmtDeclaration::trusted));
    ::fixy::check::pass(kTest, "  the trust of a profile is its measure on its CPUs, and else the declaration\n");
}

// A ladder takes the faster rate of a kept measured profile at each point,
// in the unit of the point, where the kept ladder has the same points and
// the same cache points, and keeps its own faster rates.  A kept ladder of
// other points, a kept ladder of other cache points, and a kept profile of
// the defaults give no rate.  The loads of the kept calibrations stand
// before the loads of the profile, and a profile keeps the last loads.
void test_keep_faster_ladders() {
    HostIdentity const identity = fixed_identity("6.17.9");
    HostProfile profile = measured_profile(identity);
    HostProfile kept = measured_profile(identity);
    RateLadder kept_reads{.points = 3, .cache_points = 2};
    kept_reads.set_cache_rate(0, BytesPerKilocycle{63000});
    kept_reads.set_cache_rate(1, BytesPerKilocycle{30000});
    kept_reads.set_memory_rate(2, MegabytesPerSecond{59000});
    kept.set_ladder(LadderKind::TwoReads, kept_reads);
    RateLadder kept_fills{.points = 2, .cache_points = 1};
    kept_fills.set_cache_rate(0, BytesPerKilocycle{99000});
    kept_fills.set_memory_rate(1, MegabytesPerSecond{99000});
    kept.set_ladder(LadderKind::Fill, kept_fills);
    RateLadder kept_copies{.points = 1, .cache_points = 1};
    kept_copies.set_cache_rate(0, BytesPerKilocycle{99000});
    kept.set_ladder(LadderKind::Copy, kept_copies);
    kept.add_calibration_load(HostLoad{7});
    CRUCIBLE_TEST_ASSERT(kTest, profile.keep_faster_ladders(kept) == 2);
    constexpr ::fixy::FixedArray<HostLoad, 5> kFolded{HostLoad{591}, HostLoad{43}, HostLoad{7}, HostLoad{591},
                                                      HostLoad{43}};
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(profile.calibration_loads(), kFolded.view()));
    RateLadder const reads = profile.ladder(LadderKind::TwoReads);
    CRUCIBLE_TEST_ASSERT(kTest, reads.points == 3 && reads.raw_at(0) == 63000 && reads.raw_at(1) == 32000
                                    && reads.raw_at(2) == 59000);
    RateLadder const fills = profile.ladder(LadderKind::Fill);
    CRUCIBLE_TEST_ASSERT(kTest, fills.points == 2 && fills.cache_points == 2 && fills.raw_at(0) == 31700
                                    && fills.raw_at(1) == 25900);
    CRUCIBLE_TEST_ASSERT(kTest, profile.ladder(LadderKind::Copy).points == 0);
    CRUCIBLE_TEST_ASSERT(kTest, profile.keep_faster_ladders(kept) == 0);
    ShapeTree const tree{};
    plant_two_nodes(tree, "32768K");
    Topology const topo = probe(tree);
    HostProfile defaults = HostProfile::defaults_of(kTest.cap().alloc, topo, host_identity_of(topo, "6.17.9"));
    CRUCIBLE_TEST_ASSERT(kTest, defaults.keep_faster_ladders(kept) == 0);
    CRUCIBLE_TEST_ASSERT(kTest,
                         profile.keep_faster_ladders(defaults) == 0 && profile.ladder(LadderKind::TwoReads) == reads);
    // The profile keeps the loads of the last calibrations when it has more
    // than the most.
    HostProfile many = measured_profile(identity);
    for (std::uint16_t load = 0; load < calibration_loads_most; ++load) {
        many.add_calibration_load(HostLoad{load});
    }
    CRUCIBLE_TEST_ASSERT(kTest, many.calibration_loads().size() == calibration_loads_most
                                    && *many.calibration_loads().get(0).expect("the oldest load") == HostLoad{0});
    ::fixy::check::pass(kTest, "  a ladder keeps the faster rate of a kept measured profile at each point\n");
}

// The load of a kept file gives the measures for its own identity, and the
// defaults of the facts for each other identity and for a missing file.
void test_load_ignores_a_stale_file() {
    ShapeTree const tree{};
    plant_two_nodes(tree, "32768K");
    Topology const topo = probe(tree);
    HostIdentity const identity = host_identity_of(topo, "6.17.9");
    HostProfile const profile = measured_profile(identity);
    ::foundation::core::HeapText const text =
        format_host_profile(kTest.cap().alloc, profile).expect("a profile of two groups fits its capacity");
    ::fixy::FixedText<32> const name = profile_file_name(identity);
    PlantText relative{};
    relative.append(::fixy::TextView{"profiles/"}).expect("a planted path fits 128 characters");
    relative.append(name.view()).expect("a planted path fits 128 characters");
    tree.write(relative.view(), text.view().prefix_up_to(text.view().size() - 1));

    ::foundation::os::PathText<::fixy::kPathBytes> path{};
    path.append(tree.root()).expect("the root fits a path");
    path.append(::fixy::TextView{"/"}).expect("the path fits");
    path.append(relative.view()).expect("the path fits");
    auto const absolute = ::foundation::os::mint_absolute_path_text(path).expect("the tree has an absolute root");
    HostProfile const loaded =
        load_host_profile(kTest.cap().io, kTest.cap().block, kTest.cap().alloc, absolute.c_text(), topo, identity);
    CRUCIBLE_TEST_ASSERT(kTest, loaded.origin() == ProfileOrigin::Measured && is_same_profile(loaded, profile));
    HostProfile const stale = load_host_profile(kTest.cap().io, kTest.cap().block, kTest.cap().alloc, absolute.c_text(),
                                                topo, host_identity_of(topo, "6.18.1"));
    CRUCIBLE_TEST_ASSERT(kTest, stale.origin() == ProfileOrigin::Defaults && stale.groups().size() == 4);
    ::fixy::check::pass(kTest, "  a kept profile loads for its identity, and a stale identity loads the defaults\n");
}

// The L3 group level of a matrix: measured when each group hands off faster
// inside than out, contradicted when one pair does not, and declared for one
// group or for groups with no handoff inside.
void test_group_level_of_the_matrix() {
    HostIdentity const identity = fixed_identity("6.17.9");
    HostProfile const measured = measured_profile(identity);
    CRUCIBLE_TEST_ASSERT(kTest, group_confidence_of(measured) == LevelConfidence::measured);

    ::fixy::FixedArray<AffinityMask, 2> const groups{mask("0-7"), mask("8-15")};
    HostProfile flat = HostProfile::measured_of(kTest.cap().alloc, identity, groups.view());
    flat.set_handoff(group(0), group(0), Nanoseconds{60});
    flat.set_handoff(group(0), group(1), Nanoseconds{70});
    flat.set_handoff(group(1), group(0), Nanoseconds{180});
    flat.set_handoff(group(1), group(1), Nanoseconds{60});
    CRUCIBLE_TEST_ASSERT(kTest, group_confidence_of(flat) == LevelConfidence::contradicted);

    HostProfile lone = HostProfile::measured_of(kTest.cap().alloc, identity, groups.view());
    lone.set_handoff(group(0), group(1), Nanoseconds{180});
    lone.set_handoff(group(1), group(0), Nanoseconds{180});
    CRUCIBLE_TEST_ASSERT(kTest, group_confidence_of(lone) == LevelConfidence::declared);
    ::fixy::FixedArray<AffinityMask, 1> const one{mask("0-15")};
    HostProfile const single = HostProfile::measured_of(kTest.cap().alloc, identity, one.view());
    CRUCIBLE_TEST_ASSERT(kTest, group_confidence_of(single) == LevelConfidence::declared);
    ::fixy::check::pass(kTest, "  the L3 group level of a matrix is measured, contradicted or cannot tell\n");
}

// The directory of the profiles of the test tree, with the text of tail after
// the root of the tree.
[[nodiscard]] ::fixy::Option<ProfileDirectory> directory_in(ShapeTree const& tree, ::fixy::TextView tail) {
    ProfileDirectory directory{};
    directory.append(tree.root()).expect("the root fits a path");
    directory.append(tail).expect("the path fits");
    return ::fixy::Option<ProfileDirectory>::some(directory);
}

// The load of a profile reads the file of the identity of the running kernel
// in the directory that the caller gives, here a temporary tree, also with
// trailing slashes.  A file of version 2 and no directory give the defaults.
void test_load_of_a_profile_in_a_directory() {
    ShapeTree const tree{};
    plant_two_nodes(tree, "32768K");
    Topology const topo = probe(tree);
    ::fixy::FixedText<64> const kernel = read_kernel_release(kTest.cap().io, kTest.cap().block);
    HostIdentity const identity = host_identity_of(topo, kernel.view());
    HostProfile const profile = measured_profile(identity);
    ::foundation::core::HeapText const text =
        format_host_profile(kTest.cap().alloc, profile).expect("a profile of two groups fits its capacity");
    ::fixy::FixedText<32> const name = profile_file_name(identity);
    PlantText relative{};
    relative.append(::fixy::TextView{"cache/crucible/host-profiles/"}).expect("a planted path fits 128 characters");
    relative.append(name.view()).expect("a planted path fits 128 characters");
    tree.write(relative.view(), text.view().prefix_up_to(text.view().size() - 1));

    ::fixy::Option<ProfileDirectory> const directory = directory_in(tree, "/cache/crucible/host-profiles");
    HostProfile const loaded =
        load_host_profile_in(kTest.cap().io, kTest.cap().block, kTest.cap().alloc, topo, directory);
    CRUCIBLE_TEST_ASSERT(kTest, loaded.origin() == ProfileOrigin::Measured && is_same_profile(loaded, profile));
    CRUCIBLE_TEST_ASSERT(
        kTest,
        trust_of(loaded, SmtDeclaration::trusted).trust_of_core(topo, CpuIndex{0}).confidence(TopologyLevel::sibling)
            == LevelConfidence::contradicted);
    HostProfile const slashed = load_host_profile_in(kTest.cap().io, kTest.cap().block, kTest.cap().alloc, topo,
                                                     directory_in(tree, "/cache/crucible/host-profiles//"));
    CRUCIBLE_TEST_ASSERT(kTest, slashed.origin() == ProfileOrigin::Measured && is_same_profile(slashed, profile));

    ::fixy::Option<ProfileDirectory> const no_directory{};
    HostProfile const bare =
        load_host_profile_in(kTest.cap().io, kTest.cap().block, kTest.cap().alloc, topo, no_directory);
    CRUCIBLE_TEST_ASSERT(kTest, bare.origin() == ProfileOrigin::Defaults && bare.trust().is_none());

    ::foundation::core::Box<::fixy::FixedText<host_profile_capacity>> old =
        ::foundation::core::mint_box<::fixy::FixedText<host_profile_capacity>>(kTest.cap().alloc);
    old->append(::fixy::TextView{"crucible-host-profile 6"}).expect("a header fits the capacity");
    old->append(text.view().suffix_after(::fixy::TextView{"crucible-host-profile 7"}.size()))
        .expect("a profile of two groups fits its capacity");
    tree.write(relative.view(), old->view().prefix_up_to(old->view().size() - 1));
    HostProfile const refused =
        load_host_profile_in(kTest.cap().io, kTest.cap().block, kTest.cap().alloc, topo, directory);
    CRUCIBLE_TEST_ASSERT(kTest, refused.origin() == ProfileOrigin::Defaults && refused.trust().is_none());
    ::fixy::check::pass(kTest, "  a profile loads from the directory of the caller, and an old file gives defaults\n");
}

// The identity moves with each fact and with the kernel, and the same facts
// give the same identity.
void test_identity_moves_with_the_facts() {
    ShapeTree const first_tree{};
    plant_two_nodes(first_tree, "32768K");
    ShapeTree const same_tree{};
    plant_two_nodes(same_tree, "32768K");
    ShapeTree const stacked_tree{};
    plant_two_nodes(stacked_tree, "98304K");
    Topology const first = probe(first_tree);
    Topology const same = probe(same_tree);
    Topology const stacked = probe(stacked_tree);
    CRUCIBLE_TEST_ASSERT(kTest, host_identity_of(first, "6.17.9") == host_identity_of(same, "6.17.9"));
    CRUCIBLE_TEST_ASSERT(kTest, host_identity_of(first, "6.17.9").facts != host_identity_of(stacked, "6.17.9").facts);
    CRUCIBLE_TEST_ASSERT(kTest, host_identity_of(first, "6.17.9") != host_identity_of(first, "6.18.0"));
    ::fixy::FixedText<32> const old_name = profile_file_name(host_identity_of(first, "6.17.9"));
    ::fixy::FixedText<32> const new_name = profile_file_name(host_identity_of(first, "6.18.0"));
    CRUCIBLE_TEST_ASSERT(kTest, old_name != new_name);
    ::fixy::check::pass(kTest, "  the identity of a host moves with each fact and with the kernel\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_host_profile:\n");
    test_defaults_follow_the_facts();
    test_round_trip_and_refusals();
    test_load_ignores_a_stale_file();
    test_identity_moves_with_the_facts();
    test_trust_of_a_profile();
    test_keep_faster_ladders();
    test_group_level_of_the_matrix();
    test_load_of_a_profile_in_a_directory();
    ::fixy::check::pass(kTest, "test_host_profile: ALL PASSED\n");
    return 0;
}
