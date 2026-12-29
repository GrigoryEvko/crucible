#pragma once

// The BPF objects that each build with a BPF substrate embeds, for a test that
// does the same check on each of them.
//
//   for_each_perf_object(visit)   visit(name, bytes) for each of the 9 objects
//                       of the perf layer: the 8 facades and the program that
//                       gives a load the global ids of its thread
//   for_each_stub_object(visit)   visit(name, bytes) for each of the 27 stubs
//                       of continuous monitoring, which have no facade
//   for_each_embedded_object(visit)   visit(function, bytes) for each object that
//                       BpfObjects.h declares, with the name of its function.
//                       The walk reads the declarations, so an object of a new
//                       program needs no line here
//
// SenseHub v2 is in no walk, because no configuration of the gate compiles it.
// A new program of CMakeLists.txt needs its line in one of the first two walks,
// and test_perf_bpf_objects compares their count with the third.

#include <crucible/perf/detail/BpfObjects.h>
#include <fixy/Core.h>
#include <foundation/reflect/ReflectionList.h>

#include <cstddef>
#include <meta>

namespace crucible::test {

// The count of the calls of each walk.
inline constexpr std::size_t kPerfObjects = 9;
inline constexpr std::size_t kStubObjects = 27;

template <class Visit>
void for_each_perf_object(Visit visit) noexcept {
    namespace perf = ::crucible::perf::detail;
    visit(::fixy::TextView{"caller_ids"}, perf::caller_ids_bpf_object());
    visit(::fixy::TextView{"sense_hub"}, perf::sense_hub_bpf_object());
    visit(::fixy::TextView{"sched_switch"}, perf::sched_switch_bpf_object());
    visit(::fixy::TextView{"pmu_sample"}, perf::pmu_sample_bpf_object());
    visit(::fixy::TextView{"lock_contention"}, perf::lock_contention_bpf_object());
    visit(::fixy::TextView{"syscall_latency"}, perf::syscall_latency_bpf_object());
    visit(::fixy::TextView{"sched_tp_btf"}, perf::sched_tp_btf_bpf_object());
    visit(::fixy::TextView{"syscall_tp_btf"}, perf::syscall_tp_btf_bpf_object());
    visit(::fixy::TextView{"steal_clock"}, perf::steal_clock_bpf_object());
}

template <class Visit>
void for_each_stub_object(Visit visit) noexcept {
    namespace perf = ::crucible::perf::detail;
    visit(::fixy::TextView{"cntp_dp_tc_ingress_classify"}, perf::cntp_dp_tc_ingress_classify_bpf_object());
    visit(::fixy::TextView{"cntp_dp_tc_egress_classify"}, perf::cntp_dp_tc_egress_classify_bpf_object());
    visit(::fixy::TextView{"cntp_dp_pacing_budget"}, perf::cntp_dp_pacing_budget_bpf_object());
    visit(::fixy::TextView{"cntp_dp_queue_backlog"}, perf::cntp_dp_queue_backlog_bpf_object());
    visit(::fixy::TextView{"cntp_dp_fq_budget"}, perf::cntp_dp_fq_budget_bpf_object());
    visit(::fixy::TextView{"cntp_xdp_flow_filter"}, perf::cntp_xdp_flow_filter_bpf_object());
    visit(::fixy::TextView{"cntp_tc_egress_mark"}, perf::cntp_tc_egress_mark_bpf_object());
    visit(::fixy::TextView{"cntp_sk_msg_credit_gate"}, perf::cntp_sk_msg_credit_gate_bpf_object());
    visit(::fixy::TextView{"cntp_sock_ops_telemetry"}, perf::cntp_sock_ops_telemetry_bpf_object());
    visit(::fixy::TextView{"cntp_ecn_ce_mark_sample"}, perf::cntp_ecn_ce_mark_sample_bpf_object());
    visit(::fixy::TextView{"cntp_wip_fq_pacing_sample"}, perf::cntp_wip_fq_pacing_sample_bpf_object());
    visit(::fixy::TextView{"cntp_wip_bbr_model_sample"}, perf::cntp_wip_bbr_model_sample_bpf_object());
    visit(::fixy::TextView{"cntp_wip_ack_clock_sample"}, perf::cntp_wip_ack_clock_sample_bpf_object());
    visit(::fixy::TextView{"cntp_wip_loss_recovery_sample"}, perf::cntp_wip_loss_recovery_sample_bpf_object());
    visit(::fixy::TextView{"warden_socket_lifecycle"}, perf::warden_socket_lifecycle_bpf_object());
    visit(::fixy::TextView{"canopy_gossip_xdp_tx"}, perf::canopy_gossip_xdp_tx_bpf_object());
    visit(::fixy::TextView{"canopy_peer_liveness_probe"}, perf::canopy_peer_liveness_probe_bpf_object());
    visit(::fixy::TextView{"canopy_gossip_fanout_sample"}, perf::canopy_gossip_fanout_sample_bpf_object());
    visit(::fixy::TextView{"topology_xdp_rx_timestamp_probe"}, perf::topology_xdp_rx_timestamp_probe_bpf_object());
    visit(::fixy::TextView{"topology_napi_pressure_probe"}, perf::topology_napi_pressure_probe_bpf_object());
    visit(::fixy::TextView{"topology_qdisc_backlog_probe"}, perf::topology_qdisc_backlog_probe_bpf_object());
    visit(::fixy::TextView{"topology_lldp_rx_sample"}, perf::topology_lldp_rx_sample_bpf_object());
    visit(::fixy::TextView{"observe_tcp_flow_sample"}, perf::observe_tcp_flow_sample_bpf_object());
    visit(::fixy::TextView{"observe_packet_loss_sample"}, perf::observe_packet_loss_sample_bpf_object());
    visit(::fixy::TextView{"observe_ecn_sample"}, perf::observe_ecn_sample_bpf_object());
    visit(::fixy::TextView{"cog_nic_cog_probe"}, perf::cog_nic_cog_probe_bpf_object());
    visit(::fixy::TextView{"cog_offload_cap_probe"}, perf::cog_offload_cap_probe_bpf_object());
}

// True for the function of an object that the build embeds.
[[nodiscard]] consteval bool gives_embedded_object(std::meta::info member) noexcept {
    if (!std::meta::is_function(member) || !std::meta::has_identifier(member)) return false;
    ::fixy::TextView const name = ::fixy::identifier_text(member);
    return ::fixy::ends_with(name, "_bpf_object") && name != ::fixy::TextView{"sense_hub_v2_bpf_object"};
}

template <class Visit>
void for_each_embedded_object(Visit visit) noexcept {
    static constexpr ::foundation::reflect::ReflectionList members = ::foundation::reflect::reflection_list(
        std::meta::members_of(^^::crucible::perf::detail, std::meta::access_context::current()));
    template for (constexpr std::meta::info member : members) {
        if constexpr (gives_embedded_object(member)) visit(::fixy::identifier_text(member), [:member:]());
    }
}

}  // namespace crucible::test
