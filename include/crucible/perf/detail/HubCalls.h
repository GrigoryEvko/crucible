#pragma once

// The system calls that the sense hub counts, and the groups that a call in progress can
// still change.
//
// A program of many functions runs at the exit of a call only when the attach came before
// the call.  So a call that is in progress at the load ends later with no count, and the
// kernel counts no skipped run for it.  The load looks one time at each thread of the process
// (count_open_calls of src/perf/SenseHub.cpp), and this header reads what the kernel tells
// about one thread.  test_bpf_load_prepare holds the table to the object and to the numbers
// of the kernel.

#include <crucible/perf/ProcText.h>
#include <crucible/perf/SenseHub.h>
#include <crucible/perf/detail/HubPrograms.h>

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::perf::detail {

// A counted call: its name, its number on x86-64, which alone has the forms of many
// functions, and the group of its counters.
struct HubCall final {
    ::fixy::TextView name{};
    std::uint64_t number = 0;
    HubGroup group = HubGroup::file_io;
    std::uint8_t pad_after_group = 0;
    std::uint16_t pad_before_the_end = 0;
    std::uint32_t pad_at_the_end = 0;
};

inline constexpr ::fixy::FixedArray<HubCall, 18> kHubCalls{
    HubCall{"read", 0, HubGroup::file_io},          HubCall{"write", 1, HubGroup::file_io},
    HubCall{"close", 3, HubGroup::descriptors},     HubCall{"mmap", 9, HubGroup::address_space},
    HubCall{"munmap", 11, HubGroup::address_space}, HubCall{"brk", 12, HubGroup::address_space},
    HubCall{"readv", 19, HubGroup::file_io},        HubCall{"writev", 20, HubGroup::file_io},
    HubCall{"socket", 41, HubGroup::descriptors},   HubCall{"sendto", 44, HubGroup::socket_io},
    HubCall{"recvfrom", 45, HubGroup::socket_io},   HubCall{"sendmsg", 46, HubGroup::socket_io},
    HubCall{"recvmsg", 47, HubGroup::socket_io},    HubCall{"clone", 56, HubGroup::threads},
    HubCall{"futex", 202, HubGroup::futexes},       HubCall{"openat", 257, HubGroup::descriptors},
    HubCall{"clone3", 435, HubGroup::threads},      HubCall{"openat2", 437, HubGroup::descriptors},
};

// True when text, the file syscall of a thread in /proc, says that the thread runs.  The
// kernel then does not tell its call.
[[nodiscard]] constexpr bool tells_a_running_thread(::fixy::TextView text) noexcept {
    return ::fixy::starts_with(text, "running");
}

// The groups that the call of a thread can still change, where text is the file syscall of
// the thread: the group of a counted call, and no value for another call and for a thread
// that waits outside of a call.  A text that names no call gives each group of the system
// calls, because the thread can be in any of them.  Complexity: linear in the table.
[[nodiscard]] constexpr ::fixy::Option<HubGroupRange> groups_of_open_call(::fixy::TextView text) noexcept {
    // "-1" is a thread that waits outside of a call, such as in a page fault.
    if (::fixy::starts_with(text, "-1")) return ::fixy::none;
    CRUCIBLE_LET_ELSE(number, proc_text::take_decimal(text), ::fixy::some(kSystemCallGroups));
    for (HubCall const& call : kHubCalls) {
        if (call.number == number) return ::fixy::some(HubGroupRange{.first = call.group, .last = call.group});
    }
    return ::fixy::none;
}

}  // namespace crucible::perf::detail
