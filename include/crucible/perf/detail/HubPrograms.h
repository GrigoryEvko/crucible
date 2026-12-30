#pragma once

// The programs of the sense hub and the groups whose counters each one fills.
//
// A window of the hub gives each group its own count of lost runs, so it needs
// the group of each program.  test_bpf_load_prepare holds the table to the
// object: each program of sense_hub.bpf.c has one row, and each row names a
// program.  A program with no row would count its lost runs in each group.

#include <crucible/perf/SenseHub.h>

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::perf::detail {

// A program, and the first and the last of its groups.  Only the two programs of the form
// probed_functions fill more than one group.
struct HubProgram final {
    ::fixy::TextView name{};
    HubGroup first = HubGroup::file_io;
    HubGroup last = HubGroup::file_io;
    std::uint16_t pad_after_last = 0;
    std::uint32_t pad_at_the_end = 0;
};

// A program that fills one group.
[[nodiscard]] constexpr HubProgram program_of(::fixy::TextView name, HubGroup group) noexcept {
    return HubProgram{.name = name, .first = group, .last = group};
}

// Some groups that stand together, with the first and the last of them.
struct HubGroupRange final {
    HubGroup first = HubGroup::file_io;
    HubGroup last = HubGroup::file_io;
};

// The groups that program fills.
[[nodiscard]] constexpr HubGroupRange groups_of(HubProgram const& program) noexcept {
    return HubGroupRange{.first = program.first, .last = program.last};
}

// The groups of the system calls.
inline constexpr HubGroupRange kSystemCallGroups{.first = HubGroup::file_io, .last = HubGroup::threads};

inline constexpr ::fixy::FixedArray<HubProgram, 70> kHubPrograms{
    // The form probed_functions.
    HubProgram{"sense_call_enters", kSystemCallGroups.first, kSystemCallGroups.last},
    HubProgram{"sense_call_exits", kSystemCallGroups.first, kSystemCallGroups.last},
    // The form traced_functions.
    program_of("sense_descriptor_enters", HubGroup::descriptors),
    program_of("sense_futex_enters", HubGroup::futexes),
    program_of("sense_file_exits", HubGroup::file_io),
    program_of("sense_socket_exits", HubGroup::socket_io),
    program_of("sense_descriptor_exits", HubGroup::descriptors),
    program_of("sense_memory_exits", HubGroup::address_space),
    program_of("sense_futex_exits", HubGroup::futexes),
    program_of("sense_thread_exits", HubGroup::threads),
    // The form tracepoints.
    program_of("sense_read_exit", HubGroup::file_io),
    program_of("sense_readv_exit", HubGroup::file_io),
    program_of("sense_write_exit", HubGroup::file_io),
    program_of("sense_writev_exit", HubGroup::file_io),
    program_of("sense_sendto_exit", HubGroup::socket_io),
    program_of("sense_sendmsg_exit", HubGroup::socket_io),
    program_of("sense_recvfrom_exit", HubGroup::socket_io),
    program_of("sense_recvmsg_exit", HubGroup::socket_io),
    program_of("sense_socket_enter", HubGroup::descriptors),
    program_of("sense_socket_exit", HubGroup::descriptors),
    program_of("sense_openat_exit", HubGroup::descriptors),
    program_of("sense_openat2_exit", HubGroup::descriptors),
    program_of("sense_close_enter", HubGroup::descriptors),
    program_of("sense_mmap_exit", HubGroup::address_space),
    program_of("sense_munmap_enter", HubGroup::address_space),
    program_of("sense_brk_exit", HubGroup::address_space),
    program_of("sense_futex_enter", HubGroup::futexes),
    program_of("sense_futex_exit", HubGroup::futexes),
    program_of("sense_clone_exit", HubGroup::threads),
    program_of("sense_clone3_exit", HubGroup::threads),
    // The programs of the other events, which each form has.
    program_of("sense_tcp_state", HubGroup::tcp_states),
    program_of("sense_tcp_retransmit", HubGroup::tcp_events),
    program_of("sense_sk_error", HubGroup::tcp_events),
    program_of("sense_tcp_probe", HubGroup::tcp_events),
    program_of("sense_cong_state", HubGroup::tcp_events),
    program_of("sense_page_fault", HubGroup::page_faults),
    program_of("sense_rss_stat", HubGroup::resident_memory),
    program_of("sense_sched_switch", HubGroup::scheduler),
    program_of("sense_migrate", HubGroup::scheduler),
    program_of("sense_runtime", HubGroup::scheduler),
    program_of("sense_stat_sleep", HubGroup::scheduler),
    program_of("sense_stat_iowait", HubGroup::scheduler),
    program_of("sense_stat_blocked", HubGroup::scheduler),
    program_of("sense_waking", HubGroup::scheduler),
    program_of("sense_process_exit", HubGroup::scheduler),
    program_of("sense_lock_begin", HubGroup::kernel_locks),
    program_of("sense_lock_end", HubGroup::kernel_locks),
    program_of("sense_reclaim_begin", HubGroup::reclaim),
    program_of("sense_reclaim_end", HubGroup::reclaim),
    program_of("sense_oom_retry", HubGroup::reclaim),
    program_of("sense_block_io_start", HubGroup::disk),
    program_of("sense_block_io_done", HubGroup::disk),
    program_of("sense_block_unplug", HubGroup::disk),
    program_of("sense_page_cache_add", HubGroup::page_cache),
    program_of("sense_readahead", HubGroup::page_cache),
    program_of("sense_dirty_pages", HubGroup::page_cache),
    program_of("sense_signal", HubGroup::signals),
    program_of("sense_tcp_reset", HubGroup::packets),
    program_of("sense_skb_drop", HubGroup::packets),
    program_of("sense_softirq_entry", HubGroup::softirqs),
    program_of("sense_softirq_exit", HubGroup::softirqs),
    program_of("sense_write_folio", HubGroup::host_memory),
    program_of("sense_thp_collapse", HubGroup::host_memory),
    program_of("sense_migrate_pages", HubGroup::host_memory),
    program_of("sense_compaction_end", HubGroup::host_memory),
    program_of("sense_extfrag", HubGroup::host_memory),
    program_of("sense_cpu_freq", HubGroup::cpu_clock),
    program_of("sense_oom_kill", HubGroup::host_alarms),
    program_of("sense_thermal_trip", HubGroup::host_alarms),
    program_of("sense_mce", HubGroup::host_alarms),
};

// The row of the program of name, or a row of each group for a name of no row.
// Complexity: linear in the table.
[[nodiscard]] constexpr HubProgram find_hub_program(::fixy::TextView name) noexcept {
    for (HubProgram const& program : kHubPrograms) {
        if (program.name == name) return program;
    }
    return HubProgram{.first = HubGroup::file_io, .last = HubGroup::host_alarms};
}

}  // namespace crucible::perf::detail
