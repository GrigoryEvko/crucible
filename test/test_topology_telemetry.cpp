#include <crucible/topology/Telemetry.h>
#include <crucible/topology/TextFields.h>
#include <crucible/topology/TopologyGraph.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/EnumName.h>

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <type_traits>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace topology = crucible::topology;
namespace eff = ::fixy;
namespace cog = crucible::cog;
namespace cntp = crucible::cntp;

static eff::ColdInitCtx init_ctx() { return eff::ColdInitCtx{::foundation::effects::testing::init()}; }

static eff::BgDrainCtx bg_ctx() { return eff::BgDrainCtx{::foundation::effects::testing::bg()}; }

static cog::CogIdentity nic() {
    cog::CogIdentity n{};
    n.uuid = cog::Uuid{0x112, 0x1};
    n.kind = cog::CogKind::NicPort;
    return n;
}

static topology::TcpInfoSnapshot tcp_sample(std::uint64_t bps, std::uint64_t rtt_us, std::uint32_t in_flight) {
    topology::CongestionSample state{
        .algorithm = cntp::CcAlgorithm::Bbr3,
        .btl_bw_bps = ::fixy::mint_refined<::fixy::positive>(bps),
        .rt_prop_us = ::fixy::mint_refined<::fixy::positive>(rtt_us),
        .cwnd_bytes = ::fixy::mint_refined<::fixy::positive>(std::uint32_t{1}),
        .ssthresh_bytes = ::fixy::mint_refined<::fixy::positive>(std::uint32_t{1}),
        .in_flight_bytes = in_flight,
        .mode = topology::CongestionMode::BbrProbeBw,
        .has_bbr = true,
    };
    return ::fixy::mint_tagged<::fixy::tags::source::TcpInfo>(state);
}

struct Samples {
    topology::DeclaredNetdevCounters counters = topology::declare_netdev_counters(topology::NetdevCounters{
        .rx_packets = 1000,
        .tx_packets = 1000,
    });
    topology::DeclaredQdiscBacklog backlog = topology::declare_qdisc_backlog(topology::QdiscBacklog{});
    topology::DeclaredSysctlSnapshot sysctl = topology::declare_sysctl_snapshot(topology::SysctlSnapshot{
        .rmem_max_bytes = 67108864,
        .wmem_max_bytes = 67108864,
    });
    topology::DeclaredNicThermalSample thermal =
        topology::declare_nic_thermal_sample(topology::NicThermalSample{.temperature_millicelsius = 41000});
};

// The error of a result that the test knows to hold one.
template <class T>
[[nodiscard]] static topology::NicTelemetryError
error_of(::fixy::Result<T, topology::NicTelemetryError> const& result) {
    return result.err().expect("the result holds an error");
}

static void test_enumerator_names() {
    using ::fixy::enum_name_text;
    CRUCIBLE_TEST_ASSERT(kTest, enum_name_text(topology::NicTelemetryError::InvalidNicCog)
                                    == ::fixy::TextView{"InvalidNicCog"});
    CRUCIBLE_TEST_ASSERT(kTest, enum_name_text(static_cast<topology::NicTelemetryError>(0xFF))
                                    == ::fixy::TextView{"<unknown NicTelemetryError>"});
    ::fixy::check::pass(kTest, "  test_enumerator_names:                PASSED\n");
}

// The table of /proc/net/dev of Linux 7.2 with two devices.  The name of the
// first device starts with the name of the second one.
constexpr ::fixy::TextView kNetdevTable =
    "Inter-|   Receive                                                |  Transmit\n"
    " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier "
    "compressed\n"
    " eth10: 7 7 7 7 7 7 7 7 7 7 7 7 7 7 7 7\n"
    "  eth1:    1000     100   11    1    1    12         13        14     2000     100   15    1    0    16      17    "
    "     18\n";

// The output of "tc -s qdisc show" of iproute2 6.17 for a device with a root
// and one child, with counts in place of its zeros.
constexpr ::fixy::TextView kQdiscText =
    "qdisc mq 0: dev eth1 root \n"
    " Sent 48904 bytes 567 pkt (dropped 3, overlimits 4 requeues 5) \n"
    " backlog 4Kb 7p requeues 5\n"
    "qdisc fq_codel 0: dev eth1 parent :1 limit 10240p flows 1024 quantum 1514 target 5ms interval 100ms\n"
    " Sent 1 bytes 1 pkt (dropped 1, overlimits 1 requeues 1) \n"
    " backlog 1b 1p requeues 1\n"
    "  maxpacket 0 drop_overlimit 0 new_flow_count 0 ecn_mark 0\n"
    "  new_flows_len 0 old_flows_len 0\n";

// The output of sysctl of procps for the keys of the snapshot.
constexpr ::fixy::TextView kSysctlText = "net.core.busy_poll = 50\n"
                                         "net.core.rmem_max = 4194304\n"
                                         "net.core.wmem_max = 2097152\n"
                                         "net.ipv4.tcp_rmem = 4096\t131072\t33554432\n"
                                         "net.ipv4.tcp_wmem = 4096\t16384\t8388608\n";

[[nodiscard]] static ::fixy::Result<topology::DeclaredNetdevCounters, topology::NicTelemetryError>
read_netdev(::fixy::TextView table, ::fixy::TextView device) {
    return topology::parse_netdev_counters(topology::tag_external_telemetry_text(table), device);
}

[[nodiscard]] static ::fixy::Result<topology::DeclaredQdiscBacklog, topology::NicTelemetryError>
read_qdisc(::fixy::TextView text) {
    return topology::parse_qdisc_backlog(topology::tag_external_telemetry_text(text));
}

[[nodiscard]] static ::fixy::Result<topology::DeclaredSysctlSnapshot, topology::NicTelemetryError>
read_sysctl(::fixy::TextView text) {
    return topology::parse_sysctl_snapshot(topology::tag_external_telemetry_text(text));
}

[[nodiscard]] static bool holds_the_counters_of_eth1(topology::NetdevCounters const& counters) {
    return counters.rx_bytes == 1000 && counters.rx_packets == 100 && counters.rx_errors == 11
        && counters.rx_dropped == 1 && counters.rx_fifo_errors == 1 && counters.tx_bytes == 2000
        && counters.tx_packets == 100 && counters.tx_errors == 15 && counters.tx_dropped == 1
        && counters.tx_fifo_errors == 0;
}

[[nodiscard]] static bool holds_the_backlog_of_the_root(topology::QdiscBacklog const& backlog) {
    return backlog.backlog_bytes == 4096 && backlog.backlog_packets == 7 && backlog.drops == 3
        && backlog.overlimits == 4;
}

[[nodiscard]] static bool holds_each_limit(topology::SysctlSnapshot const& limits) {
    return limits.rmem_max_bytes == 4194304 && limits.wmem_max_bytes == 2097152 && limits.busy_poll_us == 50
        && limits.tcp_rmem_max_bytes == 33554432 && limits.tcp_wmem_max_bytes == 8388608;
}

static void test_parsers_and_drop_rate() {
    auto const counters = read_netdev(kNetdevTable, "eth1").expect("the table of the kernel parses");
    CRUCIBLE_TEST_ASSERT(kTest, holds_the_counters_of_eth1(counters.value()));
    CRUCIBLE_TEST_ASSERT(kTest, topology::netdev_drop_ppm(counters.value()) == 15000);
    auto const backlog = read_qdisc(kQdiscText).expect("the text of tc parses");
    CRUCIBLE_TEST_ASSERT(kTest, holds_the_backlog_of_the_root(backlog.value()));
    auto const limits = read_sysctl(kSysctlText).expect("the text of sysctl parses");
    CRUCIBLE_TEST_ASSERT(kTest, holds_each_limit(limits.value()));

    CRUCIBLE_TEST_ASSERT(kTest, error_of(read_netdev("  \n", "eth1")) == topology::NicTelemetryError::EmptyInput);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(read_qdisc(" \n")) == topology::NicTelemetryError::EmptyInput);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(read_sysctl("\n")) == topology::NicTelemetryError::EmptyInput);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(read_netdev(kNetdevTable, "eth2"))
                                    == topology::NicTelemetryError::MissingRequiredField);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(read_sysctl("net.core.other = 1\n"))
                                    == topology::NicTelemetryError::MissingRequiredField);
    ::fixy::check::pass(kTest, "  test_parsers_and_drop_rate:           PASSED\n");
}

// The backlog of a text of tc with the word size in place of its size.
[[nodiscard]] static ::fixy::Result<std::uint64_t, topology::NicTelemetryError>
backlog_bytes_of(::fixy::TextView size) {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::fixy::GrowText text = ::fixy::mint_grow_text(256);
    text.append(alloc, "qdisc tbf 1: root\n Sent 0 bytes 0 pkt (dropped 0, overlimits 0 requeues 0) \n rate 8bit 1pps ")
        .expect("the text fits its maximum");
    text.append(alloc, "backlog ").expect("the text fits its maximum");
    text.append(alloc, size).expect("the text fits its maximum");
    text.append(alloc, " 0p requeues 0\n").expect("the text fits its maximum");
    ::fixy::HeapText const whole = ::fixy::freeze(std::move(text));
    return read_qdisc(whole.view()).map([](topology::DeclaredQdiscBacklog backlog) noexcept {
        return backlog.value().backlog_bytes;
    });
}

// tc writes a size as bytes, or as a whole count of 1024 or of 1048576 bytes.
// The size of a discipline with a rate estimator stands after its rate.
static void test_sizes_of_tc() {
    CRUCIBLE_TEST_ASSERT(kTest, backlog_bytes_of("312b").ok() == ::fixy::some(std::uint64_t{312}));
    CRUCIBLE_TEST_ASSERT(kTest, backlog_bytes_of("12Kb").ok() == ::fixy::some(std::uint64_t{12288}));
    CRUCIBLE_TEST_ASSERT(kTest, backlog_bytes_of("32Mb").ok() == ::fixy::some(std::uint64_t{33554432}));
    for (::fixy::TextView const size : ::fixy::FixedArray<::fixy::TextView, 6>{
             ::fixy::TextView{"312"}, ::fixy::TextView{"b"}, ::fixy::TextView{"4K"}, ::fixy::TextView{"1e+06Kb"},
             ::fixy::TextView{"-1b"}, ::fixy::TextView{"18446744073709551615Kb"}}) {
        CRUCIBLE_TEST_ASSERT(kTest, error_of(backlog_bytes_of(size)) == topology::NicTelemetryError::MalformedRecord);
    }
    ::fixy::check::pass(kTest, "  test_sizes_of_tc:                     PASSED\n");
}

// A kernel with no busy polling has no key for it.  Each other key is
// necessary, and a window of TCP has three sizes.
static void test_keys_of_sysctl() {
    auto const limits = read_sysctl("net.ipv4.tcp_wmem = 1 2 3\n"
                                    "net.ipv4.tcp_rmem = 4 5 6\n"
                                    "net.core.wmem_max = 7\n"
                                    "net.core.rmem_max = 8\n")
                            .expect("the text holds each necessary key");
    CRUCIBLE_TEST_ASSERT(kTest, limits.value().busy_poll_us == 0);
    CRUCIBLE_TEST_ASSERT(kTest, limits.value().tcp_wmem_max_bytes == 3 && limits.value().tcp_rmem_max_bytes == 6);
    CRUCIBLE_TEST_ASSERT(kTest, error_of(read_sysctl("net.core.rmem_max = 8\n"
                                                     "net.core.wmem_max = 7\n"
                                                     "net.ipv4.tcp_rmem = 4 5\n"
                                                     "net.ipv4.tcp_wmem = 1 2 3\n"))
                                    == topology::NicTelemetryError::MalformedRecord);
    ::fixy::check::pass(kTest, "  test_keys_of_sysctl:                  PASSED\n");
}

// A text that stops at any character gives an error, or it gives the values of
// the whole text.  No value of a cut text is a zero that nobody measured, and
// none is a number that lacks its last digits.
static void test_a_cut_text_gives_no_other_value() {
    for (std::size_t length = 0; length <= kNetdevTable.size(); ++length) {
        CRUCIBLE_TEST_ASSERT(kTest,
                             read_netdev(topology::text::head(kNetdevTable, length), "eth1")
                                 .match([](auto counters) { return holds_the_counters_of_eth1(counters.value()); },
                                        [](topology::NicTelemetryError) { return true; }));
    }
    for (std::size_t length = 0; length <= kQdiscText.size(); ++length) {
        CRUCIBLE_TEST_ASSERT(kTest,
                             read_qdisc(topology::text::head(kQdiscText, length))
                                 .match([](auto backlog) { return holds_the_backlog_of_the_root(backlog.value()); },
                                        [](topology::NicTelemetryError) { return true; }));
    }
    for (std::size_t length = 0; length <= kSysctlText.size(); ++length) {
        CRUCIBLE_TEST_ASSERT(kTest, read_sysctl(topology::text::head(kSysctlText, length))
                                        .match([](auto limits) { return holds_each_limit(limits.value()); },
                                               [](topology::NicTelemetryError) { return true; }));
    }
    ::fixy::check::pass(kTest, "  test_a_cut_text_gives_no_other_value: PASSED\n");
}

// Each rate of the telemetry is the floor of an exact quotient of integers,
// so it has the same value on each target.  A long double has 64 bits of
// significand on x86_64 and 113 on aarch64.  The quotient of long double of
// the first pair below gave 129678 on x86_64 and 129677 on aarch64, and the
// floor is 129677.  A sum of counters past 64 bits saturates and does not
// wrap to a small count.
static void test_integer_rates() {
    constexpr std::uint64_t top = ::fixy::max_of<std::uint64_t>;
    CRUCIBLE_TEST_ASSERT(kTest, topology::netdev_drop_ppm(topology::NetdevCounters{
                                    .rx_packets = 18182783979729537871ull,
                                    .rx_dropped = 2357907060923367012ull,
                                }) == 129677);
    CRUCIBLE_TEST_ASSERT(kTest, topology::netdev_drop_ppm(topology::NetdevCounters{
                                    .rx_packets = top,
                                    .rx_dropped = top - 1,
                                }) == 999999);
    CRUCIBLE_TEST_ASSERT(kTest, topology::netdev_drop_ppm(topology::NetdevCounters{
                                    .rx_packets = 3,
                                    .rx_dropped = 1,
                                }) == 333333);
    CRUCIBLE_TEST_ASSERT(kTest, topology::netdev_drop_ppm(topology::NetdevCounters{
                                    .rx_packets = top,
                                    .tx_packets = 2,
                                    .rx_dropped = 1,
                                }) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, topology::netdev_drop_ppm(topology::NetdevCounters{
                                    .rx_packets = 1,
                                    .rx_dropped = top,
                                    .tx_dropped = top,
                                }) == 1000000);

    topology::SysctlSnapshot const sysctl{.rmem_max_bytes = 67108864};
    CRUCIBLE_TEST_ASSERT(kTest, topology::sysctl_throughput_ceiling_bps(sysctl, 3) == 178956970666666);
    CRUCIBLE_TEST_ASSERT(
        kTest, topology::sysctl_throughput_ceiling_bps(topology::SysctlSnapshot{.rmem_max_bytes = top}, 1) == top);
    CRUCIBLE_TEST_ASSERT(kTest, topology::sysctl_throughput_ceiling_bps(topology::SysctlSnapshot{}, 1) == top);

    // A bottleneck of 80 Gbps less the fair share of 1000 bytes in flight
    // over 1000 us at 100000 ppm: 1000 * 8 * 100000 / 1000 = 800000 bps.
    Samples samples{};
    ::fixy::SequenceSource sampler = ::fixy::mint_sequence_source(init_ctx());
    ::fixy::SequenceStamp const at_one = sampler.advance();
    auto const snapshot =
        topology::mint_nic_telemetry_snapshot(nic(), 100000000000ull, samples.counters, samples.backlog, samples.sysctl,
                                              tcp_sample(80000000000ull, 1000, 1000), samples.thermal, sampler, at_one)
            .expect("a nic gives a snapshot");
    CRUCIBLE_TEST_ASSERT(
        kTest, ::fixy::narrow<std::uint64_t>(topology::compute_effective_bandwidth(snapshot).value()).value_or(0)
                   == 79999200000);
    // A penalty above the bottleneck leaves one bit per second.
    auto const starved =
        topology::mint_nic_telemetry_snapshot(nic(), 100000000000ull, samples.counters, samples.backlog, samples.sysctl,
                                              tcp_sample(1000, 1, 4000000000u), samples.thermal, sampler, at_one)
            .expect("a nic gives a snapshot");
    CRUCIBLE_TEST_ASSERT(
        kTest, ::fixy::narrow<std::uint64_t>(topology::compute_effective_bandwidth(starved).value()).value_or(0) == 1);
    ::fixy::check::pass(kTest, "  test_integer_rates:                   PASSED\n");
}

static void test_snapshot_mint() {
    Samples samples{};
    ::fixy::SequenceSource sampler = ::fixy::mint_sequence_source(init_ctx());
    ::fixy::SequenceStamp const at_one = sampler.advance();
    auto const first =
        topology::mint_nic_telemetry_snapshot(nic(), 100000000000ull, samples.counters, samples.backlog, samples.sysctl,
                                              tcp_sample(80000000000ull, 1000, 1000), samples.thermal, sampler, at_one)
            .expect("a nic gives a snapshot");
    CRUCIBLE_TEST_ASSERT(kTest, first.nic_uuid() == nic().uuid);
    CRUCIBLE_TEST_ASSERT(kTest, first.sequence() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, first.line_rate_bps().value() == 100000000000ull);
    CRUCIBLE_TEST_ASSERT(kTest, first.tcp().peek().value().btl_bw_bps.value() == 80000000000ull);
    auto const recomputed = topology::compute_effective_bandwidth(first);
    CRUCIBLE_TEST_ASSERT(kTest, std::fabs(recomputed.value() - first.effective_bandwidth_bps().value()) < 1.0);

    auto gpu = nic();
    gpu.kind = cog::CogKind::Gpu;
    auto wrong_kind = topology::mint_nic_telemetry_snapshot(gpu, 1, samples.counters, samples.backlog, samples.sysctl,
                                                            tcp_sample(1, 1, 0), samples.thermal, sampler, at_one);
    CRUCIBLE_TEST_ASSERT(kTest, wrong_kind.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, error_of(wrong_kind) == topology::NicTelemetryError::InvalidNicCog);

    auto zero = nic();
    zero.uuid = cog::Uuid{};
    auto zero_uuid = topology::mint_nic_telemetry_snapshot(zero, 1, samples.counters, samples.backlog, samples.sysctl,
                                                           tcp_sample(1, 1, 0), samples.thermal, sampler, at_one);
    CRUCIBLE_TEST_ASSERT(kTest, zero_uuid.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, error_of(zero_uuid) == topology::NicTelemetryError::InvalidNicCog);
    ::fixy::check::pass(kTest, "  test_snapshot_mint:                   PASSED\n");
}

// The grade of each sample of a snapshot is the distance from its stamp to
// the current position of the sampler.  The sequence number of the snapshot
// is the position of the stamp, and it is no grade.
static void test_snapshot_grade_comes_from_the_sampler() {
    Samples samples{};
    ::fixy::SequenceSource sampler = ::fixy::mint_sequence_source(init_ctx());
    for (int step = 0; step < 5; ++step)
        static_cast<void>(sampler.advance());
    ::fixy::SequenceStamp const at_five = sampler.stamp();
    for (int step = 0; step < 2; ++step)
        static_cast<void>(sampler.advance());

    auto const current = topology::mint_nic_telemetry_snapshot(
                             nic(), 100000000000ull, samples.counters, samples.backlog, samples.sysctl,
                             tcp_sample(80000000000ull, 1000, 1000), samples.thermal, sampler, sampler.stamp())
                             .expect("a nic gives a snapshot");
    CRUCIBLE_TEST_ASSERT(kTest, current.sequence() == 7);
    CRUCIBLE_TEST_ASSERT(kTest,
                         current.netdev().is_fresh() && current.qdisc().is_fresh() && current.sysctl().is_fresh());
    CRUCIBLE_TEST_ASSERT(kTest, current.tcp().is_fresh() && current.thermal().is_fresh());

    auto const older =
        topology::mint_nic_telemetry_snapshot(nic(), 100000000000ull, samples.counters, samples.backlog, samples.sysctl,
                                              tcp_sample(80000000000ull, 1000, 1000), samples.thermal, sampler, at_five)
            .expect("a nic gives a snapshot");
    CRUCIBLE_TEST_ASSERT(kTest, older.sequence() == 5);
    CRUCIBLE_TEST_ASSERT(kTest, older.netdev().staleness().value == 2 && older.tcp().staleness().value == 2);
    CRUCIBLE_TEST_ASSERT(kTest, older.thermal().staleness().value == 2);
    ::fixy::check::pass(kTest, "  test_snapshot_grade_comes_from_the_sampler: PASSED\n");
}

static void test_effective_bandwidth_and_history() {
    auto init = init_ctx();
    auto bg = bg_ctx();
    auto history = topology::mint_nic_telemetry_history<4>(init);
    CRUCIBLE_TEST_ASSERT(kTest, history.count(init) == 0);
    auto empty = history.current_snapshot(bg);
    CRUCIBLE_TEST_ASSERT(kTest, empty.is_err());
    CRUCIBLE_TEST_ASSERT(kTest, error_of(empty) == topology::NicTelemetryError::EmptyHistory);
    CRUCIBLE_TEST_ASSERT(kTest, history.detect_drift(bg).is_err());

    Samples samples{};
    ::fixy::SequenceSource sampler = ::fixy::mint_sequence_source(init);
    ::fixy::SequenceStamp const at_one = sampler.advance();
    auto const first =
        topology::mint_nic_telemetry_snapshot(nic(), 100000000000ull, samples.counters, samples.backlog, samples.sysctl,
                                              tcp_sample(80000000000ull, 1000, 1000), samples.thermal, sampler, at_one)
            .expect("a nic gives a snapshot");
    ::fixy::SequenceStamp const at_two = sampler.advance();
    auto const second =
        topology::mint_nic_telemetry_snapshot(nic(), 100000000000ull, samples.counters, samples.backlog, samples.sysctl,
                                              tcp_sample(50000000000ull, 1000, 1000), samples.thermal, sampler, at_two)
            .expect("a nic gives a snapshot");
    CRUCIBLE_TEST_ASSERT(kTest, first.effective_bandwidth_bps().value() > second.effective_bandwidth_bps().value());

    CRUCIBLE_TEST_ASSERT(kTest, history.record(bg, first) == topology::NicTelemetryError::None);
    CRUCIBLE_TEST_ASSERT(kTest, history.record(bg, second) == topology::NicTelemetryError::None);
    CRUCIBLE_TEST_ASSERT(kTest, history.count(bg) == 2);
    auto const current = history.current_snapshot(init).expect("the history holds two snapshots");
    CRUCIBLE_TEST_ASSERT(kTest, current.sequence() == 2);

    auto const drift = history
                           .detect_drift(bg,
                                         topology::NicTelemetryPolicy{
                                             .fairness_penalty_ppm = 100000,
                                             .drift_drop_ppm = 100000,
                                             .min_drift_samples = 2,
                                         })
                           .expect("the history holds two snapshots");
    CRUCIBLE_TEST_ASSERT(kTest, drift.degraded);
    CRUCIBLE_TEST_ASSERT(kTest, drift.bandwidth_drop_ppm > 300000);
    CRUCIBLE_TEST_ASSERT(kTest, drift.nic_uuid == nic().uuid);

    // The ring keeps the last four, so the oldest after five records is
    // the second one.
    for (std::uint64_t sequence = 3; sequence <= 5; ++sequence) {
        ::fixy::SequenceStamp const sampled = sampler.advance();
        auto const next = topology::mint_nic_telemetry_snapshot(
                              nic(), 100000000000ull, samples.counters, samples.backlog, samples.sysctl,
                              tcp_sample(50000000000ull, 1000, 1000), samples.thermal, sampler, sampled)
                              .expect("a nic gives a snapshot");
        CRUCIBLE_TEST_ASSERT(kTest, next.sequence() == sequence);
        CRUCIBLE_TEST_ASSERT(kTest, history.record(bg, next) == topology::NicTelemetryError::None);
    }
    CRUCIBLE_TEST_ASSERT(kTest, history.count(bg) == 4);
    CRUCIBLE_TEST_ASSERT(kTest,
                         history.current_snapshot(bg).expect("the history holds four snapshots").sequence() == 5);
    auto const steady = history.detect_drift(bg).expect("the history holds four snapshots");
    CRUCIBLE_TEST_ASSERT(kTest, !steady.degraded);
    CRUCIBLE_TEST_ASSERT(kTest, steady.bandwidth_drop_ppm == 0);
    ::fixy::check::pass(kTest, "  test_effective_bandwidth_and_history: PASSED\n");
}

static void test_static_gates() {
    static_assert(topology::CtxFitsNicTelemetryMint<eff::ColdInitCtx>);
    static_assert(!topology::CtxFitsNicTelemetryMint<eff::BgDrainCtx>);
    static_assert(!topology::CtxFitsNicTelemetryMint<eff::HotFgCtx>);
    static_assert(topology::CtxFitsNicTelemetryRecord<eff::BgDrainCtx>);
    static_assert(!topology::CtxFitsNicTelemetryRecord<eff::ColdInitCtx>);
    static_assert(!topology::CtxFitsNicTelemetryRecord<eff::HotFgCtx>);
    static_assert(topology::CtxFitsNicTelemetryRead<eff::ColdInitCtx>);
    static_assert(topology::CtxFitsNicTelemetryRead<eff::BgDrainCtx>);
    static_assert(!topology::CtxFitsNicTelemetryRead<eff::HotFgCtx>);
    static_assert(!topology::CtxFitsNicTelemetryRead<eff::TestRunnerCtx>);
    static_assert(!topology::CtxFitsNicTelemetryRead<int>);
    static_assert(!std::is_default_constructible_v<topology::NicTelemetrySnapshot>);
    static_assert(!std::is_default_constructible_v<topology::NicTelemetryHistory<4>>);
    static_assert(sizeof(topology::ExternalTelemetryText) == sizeof(::fixy::TextView));
    static_assert(sizeof(topology::DeclaredNetdevCounters) == sizeof(topology::NetdevCounters));
    static_assert(std::is_trivially_destructible_v<topology::NicTelemetrySnapshot>);
    // The per-socket sample and the health class of a link have two names,
    // so the telemetry headers and the graph header build in one TU.
    static_assert(std::is_enum_v<topology::CongestionState> && std::is_class_v<topology::CongestionSample>);
    ::fixy::check::pass(kTest, "  test_static_gates:                     PASSED\n");
}

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_topology_telemetry:\n");
    test_enumerator_names();
    test_parsers_and_drop_rate();
    test_sizes_of_tc();
    test_keys_of_sysctl();
    test_a_cut_text_gives_no_other_value();
    test_integer_rates();
    test_snapshot_mint();
    test_snapshot_grade_comes_from_the_sampler();
    test_effective_bandwidth_and_history();
    test_static_gates();
    ::fixy::check::pass(kTest, "test_topology_telemetry: all PASSED\n");
    return 0;
}
