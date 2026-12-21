// The verifier of the running kernel accepts each BPF object that the gate
// builds.
//
// The test opens the bytes of each of the 35 embed units of crucible_perf and
// loads the object (BpfObject::open_and_load of
// crucible/perf/detail/BpfHub.h).  It attaches no program.  The load of an
// object needs the rights of the type of its programs:
//   * trace: a tracepoint, tp_btf or perf_event program needs CAP_BPF and
//     CAP_PERFMON (can_load_bpf of perf_capabilities.h)
//   * network: an xdp, tc, sockops or sk_msg program needs CAP_NET_ADMIN too
//   * steal time: the syscall program of steal_clock names the record
//     steal_time, which only the kernel of a KVM guest whose host shares
//     steal time has.
//
// ctest runs the binary one time for each of these rights, because one exit
// code cannot say that a part of the objects loaded.  The argument names the
// rights, and no argument names trace.  Each object of the run must load, and
// a refused load fails the test.  When the process lacks the rights of the
// run, the test prints the name of each object that it does not load, and it
// ends with the exit code of a skip (skipped_test.h).  So a pass says that
// each object of the run loaded.  The gate, with no capabilities, skips the
// three runs.  The launcher crucible-caps gives no CAP_NET_ADMIN, so it loads
// the trace objects and skips the network run.  Root loads each object.
// SenseHub v2 is not in the list, because no configuration of the gate
// compiles it.

#include <crucible/perf/detail/BpfHub.h>
#include <crucible/perf/detail/BpfLoader.h>

#include <cstddef>
#include <cstdint>
#include "perf_capabilities.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Args.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Hypervisor.h>

#include <utility>

namespace {

namespace detail = crucible::perf::detail;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The rights that the load of one object needs.
enum class LoadRights : std::uint8_t {
    trace = 0,
    network = 1,
    steal_time = 2,
};

// The rights of the process, read one time at the start.
struct HeldRights {
    bool can_load_trace = false;
    bool can_load_network = false;
    bool has_steal_time = false;
};

// The objects of one run: the rights that the run loads, and the count of the
// objects of each outcome.  An object of other rights is of another run.
struct LoadCounts {
    LoadRights rights = LoadRights::trace;
    std::size_t loaded = 0;
    std::size_t skipped = 0;
    std::size_t refused = 0;
    std::size_t of_another_run = 0;
};

// True on a KVM guest whose host shares steal time.  The facts of a
// hypervisor come from CPUID, so a host that is no x86 host has none.
[[nodiscard]] bool is_kvm_with_steal_time() noexcept {
#if defined(__x86_64__)
    for (::foundation::os::HypervisorFacts const& facts : ::foundation::os::read_hypervisor_facts()) {
        for (::foundation::os::KvmFacts const& kvm : facts.kvm) {
            return kvm.features.named.test(::foundation::os::KvmFeature::steal_time);
        }
    }
#endif
    return false;
}

[[nodiscard]] HeldRights read_held_rights() noexcept {
    bool const can_load_trace = crucible::test::can_load_bpf();
    return HeldRights{.can_load_trace = can_load_trace,
                      .can_load_network = can_load_trace && crucible::test::can_load_network_bpf(),
                      .has_steal_time = can_load_trace && is_kvm_with_steal_time()};
}

// The reason of the skip of an object of the rights, or no value when the
// process holds the rights.
[[nodiscard]] ::fixy::Option<::fixy::TextView> skip_reason(HeldRights const& held, LoadRights rights) noexcept {
    if (!held.can_load_trace) {
        return ::fixy::Option<::fixy::TextView>::some("no CAP_BPF, CAP_PERFMON or CAP_DAC_READ_SEARCH");
    }
    if (rights == LoadRights::network && !held.can_load_network) {
        return ::fixy::Option<::fixy::TextView>::some("no CAP_NET_ADMIN for a network program");
    }
    if (rights == LoadRights::steal_time && !held.has_steal_time) {
        return ::fixy::Option<::fixy::TextView>::some("the host is no KVM guest with steal time");
    }
    return ::fixy::none;
}

// Loads the object of name when the process holds its rights, and counts
// the outcome.  A refused load prints the line of the loader with the error
// number of the kernel.
void load_object(LoadCounts& counts, HeldRights const& held, detail::ForeignName name, detail::ForeignBytes bytes,
                 LoadRights rights) noexcept {
    if (rights != counts.rights) {
        ++counts.of_another_run;
        return;
    }
    bool const is_skipped = skip_reason(held, rights)
                                .match(
                                    [&name](::fixy::TextView reason) noexcept {
                                        ::fixy::report(::fixy::Sink::Out, "  [skipped] {}: {}\n", name.text, reason);
                                        return true;
                                    },
                                    []() noexcept { return false; });
    if (is_skipped) {
        ++counts.skipped;
        return;
    }
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    detail::BpfObject<1> object{};
    detail::LoadSpec const spec{
        .facade = name, .object_name = name, .bytecode = bytes, .reports = crucible::perf::LoadReports::failures};
    if (!object.open_and_load(startup, spec)) {
        ::fixy::report(::fixy::Sink::Err, "  {}: the verifier refused the object\n", name.text);
        ++counts.refused;
        return;
    }
    ::fixy::report(::fixy::Sink::Out, "  {}: loaded\n", name.text);
    ++counts.loaded;
}

void load_perf_programs(LoadCounts& counts, HeldRights const& held) noexcept {
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("sense_hub"), detail::sense_hub_bpf_object(),
                LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("sched_switch"), detail::sched_switch_bpf_object(),
                LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("pmu_sample"), detail::pmu_sample_bpf_object(),
                LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("lock_contention"), detail::lock_contention_bpf_object(),
                LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("syscall_latency"), detail::syscall_latency_bpf_object(),
                LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("sched_tp_btf"), detail::sched_tp_btf_bpf_object(),
                LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("syscall_tp_btf"), detail::syscall_tp_btf_bpf_object(),
                LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("steal_clock"), detail::steal_clock_bpf_object(),
                LoadRights::steal_time);
}

void load_continuous_monitoring_stubs(LoadCounts& counts, HeldRights const& held) noexcept {
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_dp_tc_ingress_classify"),
                detail::cntp_dp_tc_ingress_classify_bpf_object(), LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_dp_tc_egress_classify"),
                detail::cntp_dp_tc_egress_classify_bpf_object(), LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_dp_pacing_budget"),
                detail::cntp_dp_pacing_budget_bpf_object(), LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_dp_queue_backlog"),
                detail::cntp_dp_queue_backlog_bpf_object(), LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_dp_fq_budget"), detail::cntp_dp_fq_budget_bpf_object(),
                LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_xdp_flow_filter"),
                detail::cntp_xdp_flow_filter_bpf_object(), LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_tc_egress_mark"),
                detail::cntp_tc_egress_mark_bpf_object(), LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_sk_msg_credit_gate"),
                detail::cntp_sk_msg_credit_gate_bpf_object(), LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_sock_ops_telemetry"),
                detail::cntp_sock_ops_telemetry_bpf_object(), LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_ecn_ce_mark_sample"),
                detail::cntp_ecn_ce_mark_sample_bpf_object(), LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_wip_fq_pacing_sample"),
                detail::cntp_wip_fq_pacing_sample_bpf_object(), LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_wip_bbr_model_sample"),
                detail::cntp_wip_bbr_model_sample_bpf_object(), LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_wip_ack_clock_sample"),
                detail::cntp_wip_ack_clock_sample_bpf_object(), LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cntp_wip_loss_recovery_sample"),
                detail::cntp_wip_loss_recovery_sample_bpf_object(), LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("warden_socket_lifecycle"),
                detail::warden_socket_lifecycle_bpf_object(), LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("canopy_gossip_xdp_tx"),
                detail::canopy_gossip_xdp_tx_bpf_object(), LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("canopy_peer_liveness_probe"),
                detail::canopy_peer_liveness_probe_bpf_object(), LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("canopy_gossip_fanout_sample"),
                detail::canopy_gossip_fanout_sample_bpf_object(), LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("topology_xdp_rx_timestamp_probe"),
                detail::topology_xdp_rx_timestamp_probe_bpf_object(), LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("topology_napi_pressure_probe"),
                detail::topology_napi_pressure_probe_bpf_object(), LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("topology_qdisc_backlog_probe"),
                detail::topology_qdisc_backlog_probe_bpf_object(), LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("topology_lldp_rx_sample"),
                detail::topology_lldp_rx_sample_bpf_object(), LoadRights::network);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("observe_tcp_flow_sample"),
                detail::observe_tcp_flow_sample_bpf_object(), LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("observe_packet_loss_sample"),
                detail::observe_packet_loss_sample_bpf_object(), LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("observe_ecn_sample"), detail::observe_ecn_sample_bpf_object(),
                LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cog_nic_cog_probe"), detail::cog_nic_cog_probe_bpf_object(),
                LoadRights::trace);
    load_object(counts, held, CRUCIBLE_PERF_FOREIGN_NAME("cog_offload_cap_probe"),
                detail::cog_offload_cap_probe_bpf_object(), LoadRights::trace);
}

// The rights that the first argument names, trace with no argument, or no
// value for another word.
[[nodiscard]] ::fixy::Option<LoadRights> rights_of_the_run() noexcept {
    ::fixy::CText const argument = ::fixy::os::args().get(1).value_or(::fixy::CText{"trace"});
    ::fixy::TextView const word = argument.view();
    if (word == ::fixy::TextView{"trace"}) return ::fixy::some(LoadRights::trace);
    if (word == ::fixy::TextView{"network"}) return ::fixy::some(LoadRights::network);
    if (word == ::fixy::TextView{"steal_time"}) return ::fixy::some(LoadRights::steal_time);
    return ::fixy::none;
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_bpf_object_loads:\n");
    ::fixy::Option<LoadRights> rights = rights_of_the_run();
    if (rights.is_none()) {
        ::fixy::report(::fixy::Sink::Err, "the argument is trace, network or steal_time\n");
        return 1;
    }
    HeldRights const held = read_held_rights();
    LoadCounts counts{.rights = std::move(rights).expect("the argument names the rights")};
    load_perf_programs(counts, held);
    load_continuous_monitoring_stubs(counts, held);
    ::fixy::report(::fixy::Sink::Out, "test_bpf_object_loads: {} loaded, {} skipped, {} refused\n", counts.loaded,
                   counts.skipped, counts.refused);
    CRUCIBLE_TEST_ASSERT(kTest, counts.loaded + counts.skipped + counts.refused + counts.of_another_run == 35);
    CRUCIBLE_TEST_ASSERT(kTest, counts.of_another_run != 35);
    CRUCIBLE_TEST_ASSERT(kTest, counts.refused == 0);
    if (counts.skipped != 0) return crucible::test::kSkippedExit;
    ::fixy::check::pass(kTest, "test_bpf_object_loads: all PASSED\n");
    return 0;
}
