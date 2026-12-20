// Each BPF object that the build embeds is an ELF object of the BPF machine.
//
// cmake/CrucibleBpf.cmake compiles each program that CMakeLists.txt names with
// crucible_bpf_program, and it embeds the object in an embed unit of
// crucible_perf.  The test calls the function of each of the 34 embed units
// and reads the head of its bytes: the ELF magic, the 64-bit class, the
// little-endian data and the machine EM_BPF.  SenseHub v2 is not in the list,
// because no configuration of the gate compiles it.  The test loads no
// program, so it needs no capability.  A BpfObject counts at most its bound of
// outcomes, and a settle past the bound gets false, with no end of the
// process.  The probe of a tracepoint finds the id file of an event only
// beneath a root of its set.

#include <crucible/perf/detail/BpfHub.h>
#include <crucible/perf/detail/BpfLoader.h>
#include <fixy/Core.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace detail = crucible::perf::detail;

namespace {

// The head of an ELF header: e_ident (16 bytes), e_type (2 bytes) and
// e_machine (2 bytes).
inline constexpr std::size_t kElfHeadBytes = 20;

// The bytes 0 to 3 of e_ident are the magic, byte 4 is the class and byte 5
// is the data encoding.  ELFCLASS64 is 2 and ELFDATA2LSB is 1.  e_machine is
// a little-endian word at byte 18, and EM_BPF is 247.
[[nodiscard]] bool is_bpf_elf_head(::fixy::View<unsigned char const, kElfHeadBytes> head) noexcept {
    bool const has_magic = head.at(::fixy::index<0>()) == 0x7fu && head.at(::fixy::index<1>()) == 'E'
                        && head.at(::fixy::index<2>()) == 'L' && head.at(::fixy::index<3>()) == 'F';
    bool const is_elf64_lsb = head.at(::fixy::index<4>()) == 2u && head.at(::fixy::index<5>()) == 1u;
    bool const is_bpf_machine = head.at(::fixy::index<18>()) == 247u && head.at(::fixy::index<19>()) == 0u;
    return has_magic && is_elf64_lsb && is_bpf_machine;
}

// Ends the test when the bytes of the object of name are empty, or when
// they do not start with the head of an ELF object of the BPF machine.
void expect_bpf_object(::fixy::TextView name, detail::ForeignBytes bytes) noexcept {
    ::fixy::View<unsigned char const> const view = detail::view_bytes(bytes);
    CRUCIBLE_TEST_ASSERT(kTest, view.size() > 0);
    bool const is_bpf_object = view.window<kElfHeadBytes>(0).match(
        [](::fixy::View<unsigned char const, kElfHeadBytes> head) noexcept { return is_bpf_elf_head(head); },
        []() noexcept { return false; });
    CRUCIBLE_TEST_ASSERT(kTest, is_bpf_object);
    ::fixy::check::pass(kTest, "  {}: {} bytes\n", name, view.size());
}

void test_perf_programs() {
    expect_bpf_object("sense_hub", detail::sense_hub_bpf_object());
    expect_bpf_object("sched_switch", detail::sched_switch_bpf_object());
    expect_bpf_object("pmu_sample", detail::pmu_sample_bpf_object());
    expect_bpf_object("lock_contention", detail::lock_contention_bpf_object());
    expect_bpf_object("syscall_latency", detail::syscall_latency_bpf_object());
    expect_bpf_object("sched_tp_btf", detail::sched_tp_btf_bpf_object());
    expect_bpf_object("syscall_tp_btf", detail::syscall_tp_btf_bpf_object());
    expect_bpf_object("steal_clock", detail::steal_clock_bpf_object());
    ::fixy::check::pass(kTest, "  test_perf_programs: PASSED\n");
}

void test_continuous_monitoring_stubs() {
    expect_bpf_object("cntp_dp_tc_ingress_classify", detail::cntp_dp_tc_ingress_classify_bpf_object());
    expect_bpf_object("cntp_dp_tc_egress_classify", detail::cntp_dp_tc_egress_classify_bpf_object());
    expect_bpf_object("cntp_dp_pacing_budget", detail::cntp_dp_pacing_budget_bpf_object());
    expect_bpf_object("cntp_dp_queue_backlog", detail::cntp_dp_queue_backlog_bpf_object());
    expect_bpf_object("cntp_dp_fq_budget", detail::cntp_dp_fq_budget_bpf_object());
    expect_bpf_object("cntp_xdp_flow_filter", detail::cntp_xdp_flow_filter_bpf_object());
    expect_bpf_object("cntp_tc_egress_mark", detail::cntp_tc_egress_mark_bpf_object());
    expect_bpf_object("cntp_sk_msg_credit_gate", detail::cntp_sk_msg_credit_gate_bpf_object());
    expect_bpf_object("cntp_sock_ops_telemetry", detail::cntp_sock_ops_telemetry_bpf_object());
    expect_bpf_object("cntp_ecn_ce_mark_sample", detail::cntp_ecn_ce_mark_sample_bpf_object());
    expect_bpf_object("cntp_wip_fq_pacing_sample", detail::cntp_wip_fq_pacing_sample_bpf_object());
    expect_bpf_object("cntp_wip_bbr_model_sample", detail::cntp_wip_bbr_model_sample_bpf_object());
    expect_bpf_object("cntp_wip_ack_clock_sample", detail::cntp_wip_ack_clock_sample_bpf_object());
    expect_bpf_object("cntp_wip_loss_recovery_sample", detail::cntp_wip_loss_recovery_sample_bpf_object());
    expect_bpf_object("warden_socket_lifecycle", detail::warden_socket_lifecycle_bpf_object());
    expect_bpf_object("canopy_gossip_xdp_tx", detail::canopy_gossip_xdp_tx_bpf_object());
    expect_bpf_object("canopy_peer_liveness_probe", detail::canopy_peer_liveness_probe_bpf_object());
    expect_bpf_object("canopy_gossip_fanout_sample", detail::canopy_gossip_fanout_sample_bpf_object());
    expect_bpf_object("topology_xdp_rx_timestamp_probe", detail::topology_xdp_rx_timestamp_probe_bpf_object());
    expect_bpf_object("topology_napi_pressure_probe", detail::topology_napi_pressure_probe_bpf_object());
    expect_bpf_object("topology_qdisc_backlog_probe", detail::topology_qdisc_backlog_probe_bpf_object());
    expect_bpf_object("topology_lldp_rx_sample", detail::topology_lldp_rx_sample_bpf_object());
    expect_bpf_object("observe_tcp_flow_sample", detail::observe_tcp_flow_sample_bpf_object());
    expect_bpf_object("observe_packet_loss_sample", detail::observe_packet_loss_sample_bpf_object());
    expect_bpf_object("observe_ecn_sample", detail::observe_ecn_sample_bpf_object());
    expect_bpf_object("cog_nic_cog_probe", detail::cog_nic_cog_probe_bpf_object());
    expect_bpf_object("cog_offload_cap_probe", detail::cog_offload_cap_probe_bpf_object());
    ::fixy::check::pass(kTest, "  test_continuous_monitoring_stubs: PASSED\n");
}

// An object of two link slots counts two outcomes.  A third settle gets false
// and counts no failure, so attach_failures() stays within its bound, and the
// process goes on.  A failed attach gives libbpf no link, so each settle takes
// the null link of a failure.
void test_settle_refuses_an_outcome_past_the_bound() {
    detail::BpfObject<2> object{};
    for (int turn = 0; turn < 3; ++turn) {
        CRUCIBLE_TEST_ASSERT(kTest, !object.settle(nullptr));
    }
    CRUCIBLE_TEST_ASSERT(kTest, object.attached().value() == 0 && object.attach_failures().value() == 2);
    ::fixy::check::pass(kTest, "  test_settle_refuses_an_outcome_past_the_bound: PASSED\n");
}

using WriteTruncate = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteTruncate>;

// The probe of a tracepoint reads the id file of the event beneath an events
// directory, and the directory opens beneath a root of the set.  A scratch
// directory beneath the tmp root stands for the events directory, so the test
// needs no tracefs and no capability.  An event with its id file reads as
// present.  An event with no id file, an events directory that does not exist
// beneath the sys root, and an events directory beneath no root of the set
// read as missing.
void test_tracepoint_probe_reads_beneath_a_root() {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kTest, ::fixy::fs::RootPlan{});
    ::fixy::fs::TemporaryDirectory const events =
        std::move(::fixy::fs::mint_temporary_directory(kTest, roots.ref()).expect("the scratch directory opens"))
            .consume();
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::make_directory_at(kTest, events.ref(), "sched_switch").is_ok());
    bool const has_id_file = ::fixy::fs::mint_file_at<WriteTruncate>(kTest, events.ref(), "sched_switch/id")
                                 .match(
                                     [](::fixy::Linear<::fixy::fs::FileOf<WriteTruncate>> opened) noexcept {
                                         return std::move(opened).consume().is_open();
                                     },
                                     [](::foundation::os::Errno) noexcept { return false; });
    CRUCIBLE_TEST_ASSERT(kTest, has_id_file);
    ::fixy::AbsolutePath const scratch =
        ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(events.path().view()))
            .expect("the path of the scratch directory passes the checks of a path");

    CRUCIBLE_TEST_ASSERT(kTest, detail::has_tracepoint_id(kTest, roots.ref(), scratch, "sched_switch"));
    CRUCIBLE_TEST_ASSERT(kTest, !detail::has_tracepoint_id(kTest, roots.ref(), scratch, "sched_wakeup"));
    CRUCIBLE_TEST_ASSERT(kTest, !detail::has_tracepoint_id(
                                    kTest, roots.ref(), ::fixy::absolute_path("/sys/no-such-events"), "sched_switch"));
    CRUCIBLE_TEST_ASSERT(kTest, !detail::has_tracepoint_id(kTest, roots.ref(),
                                                           ::fixy::absolute_path("/no-root-holds-this/events"),
                                                           "sched_switch"));
    ::fixy::check::pass(kTest, "  test_tracepoint_probe_reads_beneath_a_root: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_perf_bpf_objects:\n");
    test_perf_programs();
    test_continuous_monitoring_stubs();
    test_settle_refuses_an_outcome_past_the_bound();
    test_tracepoint_probe_reads_beneath_a_root();
    ::fixy::check::pass(kTest, "test_perf_bpf_objects: all PASSED\n");
    return 0;
}
