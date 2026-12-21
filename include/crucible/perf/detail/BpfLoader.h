#pragma once

// The adapter of the perf layer to libbpf: the names, the objects, the maps,
// the programs and the print callback of libbpf, and the probe of a
// tracepoint.  libbpf gives each of them as a raw pointer of C, and its print
// callback takes a printf format with a va_list, so the body of this header
// stands in one opt-out region of the class ABI.

#include <crucible/perf/LoadOptions.h>

#include <fixy/Core.h>
#include <fixy/Tagged.h>
#include <fixy/handle/Once.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/PathText.h>

#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include <bpf/libbpf_legacy.h>  // libbpf_get_error

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace crucible::perf::detail {

// The probe of a tracepoint reads no libbpf entity, so it stands before the
// region of libbpf.  It reads the status of the id file of the tracepoint.
// The status read judges each directory of the path with the effective ids
// and the capabilities of the process.  /sys/kernel/tracing is mode 0700
// root, so a process that is not root needs CAP_DAC_READ_SEARCH to traverse
// it, and a setcap-ed process keeps that capability for the read.  The bare
// access syscall answers for the real uid, and the kernel then clears the
// effective capabilities for the length of the check, so every tracepoint
// would probe as missing.  Root reaches the same answer either way, because
// uid 0 bypasses DAC.

// The longest path of a probe beneath its events directory: the event and
// "/id".
inline constexpr std::size_t kTracepointPathBytes = 512;

// The probe locates the events directory beneath the sys root of roots,
// opens it beneath the number of that root, and checks the id file of the
// event beneath it.  A set whose sys root did not open, and an events
// directory that the process may not open, read as a missing tracepoint.
template <::foundation::effects::IsCtx Ctx>
    requires ::fixy::fs::CtxAdmitsFs<Ctx>
[[nodiscard]] bool has_tracepoint_id(Ctx const& ctx, ::foundation::os::RootSetRef const& roots,
                                     ::fixy::AbsolutePath const& events, ::fixy::TextView event) noexcept {
    ::foundation::os::PathText<kTracepointPathBytes> path{};
    bool const is_built = path.append(event).is_ok() && path.append(::fixy::CText{"/id"}).is_ok();
    if (!is_built) return false;
    using Events = ::fixy::fs::RootedPath<::fixy::fs::read_root_rights>;
    using EventsDirectory = ::fixy::fs::DirectoryHandleOf<::fixy::fs::read_root_rights>;
    return ::fixy::fs::locate<::fixy::fs::read_root_rights>(roots, events)
        .match(
            [&ctx, &path](Events rooted) noexcept {
                return ::fixy::fs::open_directory_at(ctx, rooted)
                    .and_then([&ctx, &path](EventsDirectory directory) noexcept {
                        return ::fixy::fs::has_entry_at(ctx, directory.ref(), path.c_text());
                    })
                    .value_or(false);
            },
            [](::foundation::os::RootRefusal) noexcept { return false; });
}

// True when the kernel carries the tracepoint category_slash_event, at the
// tracefs path or at the debugfs path, each beneath the sys root of roots.
// A probe that the kernel refuses reads as a missing tracepoint.
template <::foundation::effects::IsCtx Ctx>
    requires ::fixy::fs::CtxAdmitsFs<Ctx>
[[nodiscard]] bool tracepoint_exists(Ctx const& ctx, ::foundation::os::RootSetRef const& roots,
                                     ::fixy::TextView category_slash_event) noexcept {
    return has_tracepoint_id(ctx, roots, ::fixy::absolute_path("/sys/kernel/tracing/events"), category_slash_event)
        || has_tracepoint_id(ctx, roots, ::fixy::absolute_path("/sys/kernel/debug/tracing/events"),
                             category_slash_event);
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[bpf-map]: libbpf gives its objects, maps, programs, links and names as raw pointers of C")

namespace source {
struct BpfMap {};
}  // namespace source

using Fd = ::fixy::Tagged<int, source::BpfMap>;

// A name of a BPF object, map or program.  libbpf reads it up to its zero,
// and a report reads the same characters as a TextView.  The macro
// CRUCIBLE_PERF_FOREIGN_NAME makes one from a string literal, so the pointer
// has static storage.
struct ForeignName {
    const char* abi = "";
    ::fixy::TextView text{};
};

// The bytecode of a BPF object, which an embed unit of the build holds, and
// which bpf_object__open_mem reads in place.
struct ForeignBytes {
    const unsigned char* abi = nullptr;
    std::size_t size = 0;
};

// The bytes of each BPF object that the build embeds.  cmake/CrucibleBpf.cmake
// compiles each program that CMakeLists.txt names with
// crucible_bpf_program(NAME ...), and it writes one embed unit for the
// object.  The unit holds the bytes, and it defines the function
// NAME_bpf_object.  A new program needs its declaration here, because the
// build refuses a definition with no declaration (-Wmissing-declarations).
// A build with no BPF substrate writes no embed unit and compiles no facade,
// so no unit calls these functions.
[[nodiscard]] ForeignBytes sense_hub_bpf_object() noexcept;
[[nodiscard]] ForeignBytes sched_switch_bpf_object() noexcept;
[[nodiscard]] ForeignBytes pmu_sample_bpf_object() noexcept;
[[nodiscard]] ForeignBytes lock_contention_bpf_object() noexcept;
[[nodiscard]] ForeignBytes syscall_latency_bpf_object() noexcept;
[[nodiscard]] ForeignBytes sched_tp_btf_bpf_object() noexcept;
[[nodiscard]] ForeignBytes syscall_tp_btf_bpf_object() noexcept;
[[nodiscard]] ForeignBytes steal_clock_bpf_object() noexcept;
[[nodiscard]] ForeignBytes sense_hub_v2_bpf_object() noexcept;

// The stubs of continuous monitoring, in the list of CMakeLists.txt.  A stub
// has no facade, so no unit calls its function.
[[nodiscard]] ForeignBytes cntp_dp_tc_ingress_classify_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cntp_dp_tc_egress_classify_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cntp_dp_pacing_budget_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cntp_dp_queue_backlog_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cntp_dp_fq_budget_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cntp_xdp_flow_filter_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cntp_tc_egress_mark_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cntp_sk_msg_credit_gate_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cntp_sock_ops_telemetry_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cntp_ecn_ce_mark_sample_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cntp_wip_fq_pacing_sample_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cntp_wip_bbr_model_sample_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cntp_wip_ack_clock_sample_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cntp_wip_loss_recovery_sample_bpf_object() noexcept;
[[nodiscard]] ForeignBytes warden_socket_lifecycle_bpf_object() noexcept;
[[nodiscard]] ForeignBytes canopy_gossip_xdp_tx_bpf_object() noexcept;
[[nodiscard]] ForeignBytes canopy_peer_liveness_probe_bpf_object() noexcept;
[[nodiscard]] ForeignBytes canopy_gossip_fanout_sample_bpf_object() noexcept;
[[nodiscard]] ForeignBytes topology_xdp_rx_timestamp_probe_bpf_object() noexcept;
[[nodiscard]] ForeignBytes topology_napi_pressure_probe_bpf_object() noexcept;
[[nodiscard]] ForeignBytes topology_qdisc_backlog_probe_bpf_object() noexcept;
[[nodiscard]] ForeignBytes topology_lldp_rx_sample_bpf_object() noexcept;
[[nodiscard]] ForeignBytes observe_tcp_flow_sample_bpf_object() noexcept;
[[nodiscard]] ForeignBytes observe_packet_loss_sample_bpf_object() noexcept;
[[nodiscard]] ForeignBytes observe_ecn_sample_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cog_nic_cog_probe_bpf_object() noexcept;
[[nodiscard]] ForeignBytes cog_offload_cap_probe_bpf_object() noexcept;

// The bytes of an embedded object as a read-only View.  The bytes have
// static storage in their embed unit, so the View lives as long as the
// process.
[[nodiscard]] inline ::fixy::View<unsigned char const> view_bytes(ForeignBytes bytes) noexcept {
    return ::fixy::mint_foreign_view(bytes.abi, ::fixy::ElementCount{bytes.size});
}

#define CRUCIBLE_PERF_FOREIGN_NAME(literal) \
    (::crucible::perf::detail::ForeignName{.abi = (literal), .text = ::fixy::TextView{literal}})

// A load reads the tracepoint files of tracefs, the id of the process and
// the id of the calling thread, so its context admits the file calls and
// the identity reads.  The install of the print callback of libbpf goes
// through a Once, whose loser spins with no exit, so the context owns Div.
template <class Ctx>
concept CtxFitsBpfLoad =
    ::foundation::effects::IsCtx<Ctx> && ::fixy::fs::CtxAdmitsFs<Ctx> && ::fixy::process::CtxFitsIdentityRead<Ctx>
    && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Div>;

[[nodiscard]] inline Fd map_fd(bpf_map* m) noexcept { return ::fixy::mint_tagged<source::BpfMap>(bpf_map__fd(m)); }

// The 64-bit value at key zero of a map of one element, or no value when the
// lookup fails.  Each read costs one bpf system call.
[[nodiscard]] inline ::fixy::Option<uint64_t> read_first_counter(Fd map) noexcept {
    const uint32_t key = 0;
    uint64_t value = 0;
    if (bpf_map_lookup_elem(map.value(), &key, &value) != 0) return ::fixy::none;
    return ::fixy::Option<uint64_t>::some(value);
}

// The characters of a name that libbpf gives, up to its zero.  A null name
// is empty.  The characters live as long as the libbpf object that holds
// the name.  Complexity: one pass over the characters.
[[nodiscard]] inline ::fixy::TextView foreign_name(const char* name) noexcept {
    if (name == nullptr) return ::fixy::TextView{};
    std::size_t count = 0;
    while (name[count] != '\0') {
        ++count;
    }
    return ::fixy::mint_foreign_text(name, ::fixy::ElementCount{count}).characters();
}

// True when a load with the reports wants the lines of each step.
[[nodiscard]] constexpr bool reports_each_step(LoadReports reports) noexcept {
    return reports == LoadReports::each_step;
}

// True when a load with the reports wants a line for each facade that does
// not come up.
[[nodiscard]] constexpr bool reports_failures(LoadReports reports) noexcept { return reports != LoadReports::none; }

// libbpf prints to stderr by default, which is loud on a host without
// CAP_BPF.  A load that reports each step gives libbpf this callback, which
// prints each line.  Each other load gives libbpf no callback, and libbpf
// then prints nothing (libbpf_set_print of libbpf.h).
// fixy::handle::Once carries the one-shot flag rather than
// std::call_once, whose pthread backing this path does not need.

[[gnu::format(printf, 2, 0)]] inline int libbpf_log_cb(libbpf_print_level, const char* fmt, va_list args) noexcept {
    return std::vfprintf(stderr, fmt, args);
}

// libbpf holds one print callback for the process, so the install is one per
// process too, whatever shared library asks for it.  The gate is one object
// for the process, and the install below names it for each context type.
CRUCIBLE_PROCESS_WIDE inline ::fixy::handle::Once& libbpf_log_cb_gate_() noexcept {
    static ::fixy::handle::Once once;
    return once;
}

// The first load of the process installs the callback of its reports: the
// printing one for each_step, and no callback for each other report.  So
// the reports of the first load decide the log of libbpf for the process.
// Each line of the perf layer itself goes by the reports of its own load.  A
// loser of the gate spins until the winner ends, so the context of the load
// owns Div.
template <class Ctx>
    requires ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Div>
inline void install_libbpf_log_cb_once(Ctx const& ctx, LoadReports reports) noexcept {
    libbpf_log_cb_gate_().call(ctx,
                               [reports] { libbpf_set_print(reports_each_step(reports) ? libbpf_log_cb : nullptr); });
}

// libbpf names the map "<object name>.rodata", so the match is on the
// suffix rather than on the whole name.

[[nodiscard]] inline bpf_map* find_rodata(bpf_object* obj) noexcept {
    bpf_map* map = nullptr;
    bpf_object__for_each_map(map, obj) {
        if (::fixy::ends_with(foreign_name(bpf_map__name(map)), ".rodata")) return map;
    }
    return nullptr;
}

// A load fails for the whole object when any one program names a
// tracepoint this kernel does not carry, so the missing ones lose
// their autoload flag before the load rather than after it.  Each probe
// reads beneath the sys root of roots.
template <::foundation::effects::IsCtx Ctx>
    requires ::fixy::fs::CtxAdmitsFs<Ctx>
void disable_unavailable_programs(Ctx const& ctx, ::foundation::os::RootSetRef const& roots, bpf_object* obj) noexcept {
    constexpr ::fixy::TextView kPrefix = "tracepoint/";
    bpf_program* prog = nullptr;
    bpf_object__for_each_program(prog, obj) {
        ::fixy::TextView const section = foreign_name(bpf_program__section_name(prog));
        if (!::fixy::starts_with(section, kPrefix)) continue;
        ::fixy::TextView const event =
            section.window(kPrefix.size(), section.size() - kPrefix.size()).value_or(::fixy::TextView{});
        if (!tracepoint_exists(ctx, roots, event)) {
            (void)bpf_program__set_autoload(prog, false);
        }
    }
}

// The error number of the libbpf call that gave p, or zero for a pointer
// that is no error.  libbpf 1.0 and later give null and set errno, and
// libbpf_get_error reads that errno for a null pointer, so the read is
// right only directly after the call.  An older libbpf encodes the error in
// the pointer, and libbpf_get_error decodes it.  The sign flips to the
// POSIX convention.

[[nodiscard]] inline int libbpf_errno(const void* p) noexcept { return static_cast<int>(-libbpf_get_error(p)); }

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace crucible::perf::detail
