#pragma once

// The BPF objects that the build embeds.
//
// cmake/CrucibleBpf.cmake compiles each program that CMakeLists.txt names with
// crucible_bpf_program(NAME ...), and it writes one embed unit for the object.
// The unit holds the bytes of the object, and it defines the function
// NAME_bpf_object, which gives them as a View.  The bytes have static storage,
// so the View lives as long as the process, and the model of an object can
// borrow them (crucible/perf/detail/BpfModel.h).
//
// A new program needs its declaration here, because the build refuses a
// definition with no declaration (-Wmissing-declarations).  A build with no BPF
// substrate writes no embed unit and compiles no facade, so no unit calls these
// functions.

#include <fixy/Core.h>

#include <cstdint>

namespace crucible::perf::detail {

// The bytes of one embedded object.
using ObjectBytes = ::fixy::View<std::uint8_t const>;

// The object that gives a load the global ids of its thread
// (crucible/perf/detail/GlobalTask.h).
[[nodiscard]] ObjectBytes caller_ids_bpf_object() noexcept;

// The objects of the facades.
[[nodiscard]] ObjectBytes sense_hub_bpf_object() noexcept;
[[nodiscard]] ObjectBytes sched_switch_bpf_object() noexcept;
[[nodiscard]] ObjectBytes pmu_sample_bpf_object() noexcept;
[[nodiscard]] ObjectBytes lock_contention_bpf_object() noexcept;
[[nodiscard]] ObjectBytes syscall_latency_bpf_object() noexcept;
[[nodiscard]] ObjectBytes sched_tp_btf_bpf_object() noexcept;
[[nodiscard]] ObjectBytes syscall_tp_btf_bpf_object() noexcept;
[[nodiscard]] ObjectBytes steal_clock_bpf_object() noexcept;
[[nodiscard]] ObjectBytes sense_hub_v2_bpf_object() noexcept;

// The stubs of continuous monitoring, in the list of CMakeLists.txt.  A stub
// has no facade, so no unit of the library calls its function.
[[nodiscard]] ObjectBytes cntp_dp_tc_ingress_classify_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cntp_dp_tc_egress_classify_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cntp_dp_pacing_budget_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cntp_dp_queue_backlog_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cntp_dp_fq_budget_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cntp_xdp_flow_filter_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cntp_tc_egress_mark_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cntp_sk_msg_credit_gate_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cntp_sock_ops_telemetry_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cntp_ecn_ce_mark_sample_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cntp_wip_fq_pacing_sample_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cntp_wip_bbr_model_sample_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cntp_wip_ack_clock_sample_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cntp_wip_loss_recovery_sample_bpf_object() noexcept;
[[nodiscard]] ObjectBytes warden_socket_lifecycle_bpf_object() noexcept;
[[nodiscard]] ObjectBytes canopy_gossip_xdp_tx_bpf_object() noexcept;
[[nodiscard]] ObjectBytes canopy_peer_liveness_probe_bpf_object() noexcept;
[[nodiscard]] ObjectBytes canopy_gossip_fanout_sample_bpf_object() noexcept;
[[nodiscard]] ObjectBytes topology_xdp_rx_timestamp_probe_bpf_object() noexcept;
[[nodiscard]] ObjectBytes topology_napi_pressure_probe_bpf_object() noexcept;
[[nodiscard]] ObjectBytes topology_qdisc_backlog_probe_bpf_object() noexcept;
[[nodiscard]] ObjectBytes topology_lldp_rx_sample_bpf_object() noexcept;
[[nodiscard]] ObjectBytes observe_tcp_flow_sample_bpf_object() noexcept;
[[nodiscard]] ObjectBytes observe_packet_loss_sample_bpf_object() noexcept;
[[nodiscard]] ObjectBytes observe_ecn_sample_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cog_nic_cog_probe_bpf_object() noexcept;
[[nodiscard]] ObjectBytes cog_offload_cap_probe_bpf_object() noexcept;

}  // namespace crucible::perf::detail
