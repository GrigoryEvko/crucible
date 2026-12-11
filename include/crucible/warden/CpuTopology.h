#pragma once

// CPU and NUMA placement read straight out of sysfs and procfs. A
// general topology library would cover far more than the handful of
// facts needed here, so the few files are parsed directly instead.
//
// A query that cannot read what it needs returns an empty set or a
// sentinel rather than failing, so an older kernel, a chroot or an
// unusual filesystem costs a degraded answer and nothing worse.  The one
// exception is the cap of a CPU id: each set here is an AffinityMask, and a
// list that names a CPU at or past cpu_capacity of
// foundation/algebra/lattices/AffinityLattice.h gives the refusal
// CpuPastCapacity, never a cut set.
//
// Only the two parsers below carry gnu::pure. Their answer is a
// function of the characters of the TextView they are handed, and
// that is memory the compiler models, so a reader can check the
// justification by reading the body: no file is opened and no kernel
// state is consulted.
//
// The queries that read sysfs or procfs deliberately carry no such
// attribute. gnu::pure promises the result depends only on the
// arguments and on memory the compiler can see, and the contents of
// /sys are neither. GCC 16 at -O2 acts on the promise: two source-level
// reads of one path emit a single read when the reader is marked pure
// and two when it is not. Folding is a wrong answer rather than a fast
// one for a sampling query such as cpu_cur_freq_khz, whose value moves
// every few milliseconds. Nothing here sits on a hot path, so the fold
// bought nothing worth that.
//
// Each query that reads a file, or that lists a directory, takes a
// context that owns IO and Block, because the open and the read can wait
// on the kernel.  The gate is fixy::fs::CtxAdmitsFs.  A query of the
// affinity of the calling thread can also ask the kernel through the
// affinity door, so its gate is CtxFitsAffinityQuery.  Only the two
// parsers take no context.
//
// Each query of this header is a gate: it checks the context, and it calls
// its body in src/warden/CpuTopology.cpp.  No query is hot, so an includer
// compiles the gates and not the bodies.
//
// The NUMA node of a CPU comes from the topology of fixy/os/Topology.h.  The
// owner of the warden loads one topology with Topology::load at start-up and
// lends it to each choice of a CPU, so the warden keeps no topology of its
// own and reads no sysfs file for a node.

#include <fixy/Core.h>
#include <fixy/os/Fd.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Topology.h>
#include <foundation/contracts/Pre.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::warden {

// The refusal of a CPU list that names a CPU at or past cpu_capacity, which
// no AffinityMask can hold: cpu is the first such id of the list.
struct CpuPastCapacity {
    ::fixy::CpuIndex cpu = ::fixy::CpuIndex{::foundation::algebra::lattices::AffinityMask::kEndCore};

    [[nodiscard]] friend constexpr bool operator==(CpuPastCapacity const&, CpuPastCapacity const&) noexcept = default;
};

// The CPUs of a list, or the refusal of a CPU past the capacity of a mask.
using CpuListRead = ::fixy::Result<::fixy::AffinityMask, CpuPastCapacity>;

// A query of the affinity of the calling thread reads procfs, and when
// procfs gives no answer, it asks the kernel through the affinity door of
// fixy/os/Sched.h.  So its context can open a file and read the affinity.
template <class Ctx>
concept CtxFitsAffinityQuery = ::fixy::fs::CtxAdmitsFs<Ctx> && ::fixy::sched::CtxFitsRuntimeAffinity<Ctx>;

// The topology that the owner of the warden loaded, lent to a choice of a
// CPU.  The owner keeps it for the life of each lend.
using TopologyRef = ::fixy::Ref<::fixy::topology::Topology const>;

// The roles of a set of CPUs in the choice of a CPU, for Side of
// foundation/core/Side.h.  A choice that takes two sets takes each in its
// role, so a call cannot swap them.
namespace side {

// The CPUs that the calling thread may run on.
struct AllowedCpus final {};

// The CPUs that the choice must not give.
struct ExcludedCpus final {};

}  // namespace side

struct CoreSelector {
    bool prefer_isolcpu = true;
    bool prefer_p_core = true;
    bool avoid_smt_sibling = true;
    // The CPU to take, when the calling thread may run on it.
    ::fixy::Option<::fixy::CpuIndex> explicit_cpu{};

    // The first CPU is where the timer interrupt lands by default,
    // where a newly registered interrupt is first steered, and where
    // deferred kernel callbacks run unless the command line moved them
    // elsewhere. Its hyperthread sibling shares the low-level caches
    // with that work. Both are noisier than the rest of the machine.
    //
    // This is a preference and not an exclusion: the last-resort branch
    // of select_hot_cpu still returns the first CPU when it is the only
    // one available.
    bool avoid_cpu0 = true;

    // The node whose CPUs get a bonus, or no value for no preference.
    ::fixy::Option<::fixy::topology::NumaNodeId> numa_hint{};
};

namespace detail {

// The first count characters of text, or the whole text when count is not
// less than its size.
[[nodiscard]] constexpr ::fixy::TextView text_prefix(::fixy::TextView text, std::size_t count) noexcept {
    return text.window(0, count < text.size() ? count : text.size()).value_or(::fixy::TextView{});
}

// The characters of text after its first count characters, or no character
// when count is not less than its size.
[[nodiscard]] constexpr ::fixy::TextView text_suffix(::fixy::TextView text, std::size_t count) noexcept {
    if (count >= text.size()) {
        return ::fixy::TextView{};
    }
    return text.window(count, text.size() - count).value_or(::fixy::TextView{});
}

// The characters of text with no space or tab at either end.  Complexity:
// linear in the size of text.
[[nodiscard]] constexpr ::fixy::TextView trim_blanks(::fixy::TextView text) noexcept {
    std::size_t first = text.size();
    std::size_t end = 0;
    std::size_t position = 0;
    for (char const character : text) {
        if (character != ' ' && character != '\t') {
            if (first == text.size()) {
                first = position;
            }
            end = position + 1;
        }
        ++position;
    }
    if (first == text.size()) {
        return ::fixy::TextView{};
    }
    return text.window(first, end - first).value_or(::fixy::TextView{});
}

// The id of a CPU in decimal digits, or no value for text that is not a
// run of decimal digits, and for an id past the range of a CpuIndex.  The
// parse of the Report family also reads a 0x prefix, so the walk of the
// digits refuses each character other than a digit first.
[[nodiscard]] constexpr ::fixy::Option<std::uint32_t> parse_cpu_id(::fixy::TextView digits) noexcept {
    if (digits.size() == 0) {
        return ::fixy::none;
    }
    for (char const character : digits) {
        if (character < '0' || character > '9') {
            return ::fixy::none;
        }
    }
    return ::fixy::parse<std::uint32_t>(digits).ok();
}

// Walks a kernel CPU list, which names single CPUs and inclusive ranges,
// separated by commas, as in "0-3,5,7-9,15".  Spaces and tabs around an
// entry are skipped.  on_range(first, last) takes each entry, with first at
// most last, and it gives false to stop the walk.  False for text that is
// not such a list: an entry that is not a number or a range, an id past the
// range of a CpuIndex, or a range whose end is below its start.  Complexity:
// linear in the size of text.
template <class OnRange>
[[nodiscard]] constexpr bool walk_cpulist(::fixy::TextView text, OnRange&& on_range) noexcept {
    ::fixy::TextView rest = text;
    while (rest.size() != 0) {
        std::size_t const comma = ::fixy::find(rest, ',').value_or(rest.size());
        ::fixy::TextView const entry = trim_blanks(text_prefix(rest, comma));
        rest = text_suffix(rest, comma + 1);
        if (entry.size() == 0) {
            continue;
        }

        std::size_t const dash = ::fixy::find(entry, '-').value_or(entry.size());
        CRUCIBLE_LET_ELSE(first, parse_cpu_id(text_prefix(entry, dash)), false);
        std::uint32_t last = first;
        if (dash < entry.size()) {
            CRUCIBLE_LET_ELSE(last_id, parse_cpu_id(text_suffix(entry, dash + 1)), false);
            last = last_id;
        }
        if (last < first || !on_range(first, last)) {
            return false;
        }
    }
    return true;
}

// The set of a kernel CPU list (walk_cpulist).  Text that is not such a list
// gives an empty set, and each caller treats an empty set as an unknown
// answer, so malformed text costs a degraded answer.  A list that names a
// CPU at or past cpu_capacity gives the refusal CpuPastCapacity, with the
// first such id.
//
// Pure: the answer reads only the characters of text, and it opens no
// file.  Complexity: linear in the size of text, plus the CPUs of each
// range.
[[nodiscard, gnu::pure]] constexpr CpuListRead parse_cpulist(::fixy::TextView text) noexcept {
    constexpr std::uint32_t capacity = ::foundation::algebra::lattices::cpu_capacity;
    ::fixy::AffinityMask named{};
    ::fixy::Option<CpuPastCapacity> refusal{};
    bool const is_list = walk_cpulist(text, [&named, &refusal](std::uint32_t first, std::uint32_t last) noexcept {
        if (last >= capacity) {
            refusal = ::fixy::some(CpuPastCapacity{.cpu = ::fixy::CpuIndex{first > capacity ? first : capacity}});
            return false;
        }
        named = ::fixy::AffinityLattice::join(
            named, ::fixy::AffinityMask::range(::fixy::wrapping_narrow<std::uint16_t>(first),
                                               ::fixy::wrapping_narrow<std::uint16_t>(last)));
        return true;
    });
    for (CpuPastCapacity const past : refusal) {
        return ::fixy::err(past);
    }
    if (!is_list) {
        return ::fixy::AffinityMask{};
    }
    return named;
}

// /proc/thread-self/status carries one line per field. The line of
// interest reads "Cpus_allowed_list:" followed by a tab and a CPU list.
// Status text with no such line gives an empty set.
//
// Pure: the caller hands in the already-read text, so this reads only
// the characters of status and opens no file.
[[nodiscard, gnu::pure]] constexpr CpuListRead parse_cpus_allowed_list(::fixy::TextView status) noexcept {
    constexpr ::fixy::TextView key = "Cpus_allowed_list:";
    ::fixy::TextView rest = status;
    while (rest.size() != 0) {
        std::size_t const line_end = ::fixy::find(rest, '\n').value_or(rest.size());
        ::fixy::TextView const line = text_prefix(rest, line_end);
        rest = text_suffix(rest, line_end + 1);
        if (::fixy::starts_with(line, key)) {
            return parse_cpulist(text_suffix(line, key.size()));
        }
    }
    return ::fixy::AffinityMask{};
}

// The tags of the context of a gate, which the file door takes.
using IO = ::foundation::effects::cap::IO;
using Block = ::foundation::effects::cap::Block;

// The tag IO of the context of a gate.
template <class Ctx>
[[nodiscard]] constexpr IO io_of(Ctx const& ctx) noexcept {
    return ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::IO>(ctx);
}

// The tag Block of the context of a gate.
template <class Ctx>
[[nodiscard]] constexpr Block block_of(Ctx const& ctx) noexcept {
    return ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Block>(ctx);
}

// The bodies of the queries below, in src/warden/CpuTopology.cpp.  Each
// reads sysfs or procfs with the tags of the context of its gate, so only a
// gate of this header calls one.  A read that fails gives the answer that its
// query documents.
[[nodiscard]] std::size_t read_online_cpu_count(IO io, Block block) noexcept;
[[nodiscard]] CpuListRead read_allowed_cpus_of_thread(IO io, Block block) noexcept;
[[nodiscard]] CpuListRead cpus_of_affinity(IO io, Block block,
                                           ::fixy::Option<::foundation::algebra::lattices::AffinityMask> mask) noexcept;
[[nodiscard]] CpuListRead read_isolated_cpus(IO io, Block block) noexcept;
[[nodiscard]] CpuListRead read_smt_siblings(IO io, Block block, ::fixy::CpuIndex cpu) noexcept;
[[nodiscard]] bool read_is_p_core(IO io, Block block, ::fixy::CpuIndex cpu) noexcept;
[[nodiscard]] int read_numa_node_of_device(IO io, Block block,
                                           ::foundation::os::AbsoluteCText sysfs_numa_node_path) noexcept;
[[nodiscard]] std::uint64_t read_cpu_cur_freq_khz(IO io, Block block, ::fixy::CpuIndex cpu) noexcept;
[[nodiscard]] std::uint64_t read_cpu_max_freq_khz(IO io, Block block, ::fixy::CpuIndex cpu) noexcept;
[[nodiscard]] ::fixy::Option<::fixy::CpuIndex>
select_hot_cpu_of(IO io, Block block, ::fixy::Side<side::AllowedCpus, ::fixy::AffinityMask> const& allowed,
                  TopologyRef topology, CoreSelector const& sel,
                  ::fixy::Side<side::ExcludedCpus, ::fixy::AffinityMask> const& exclude) noexcept;
[[nodiscard]] ::fixy::AffinityMask select_warm_cpus_of(::fixy::AffinityMask const& allowed, TopologyRef topology,
                                                       ::fixy::Option<::fixy::CpuIndex> hot_cpu,
                                                       ::fixy::ElementCount count) noexcept;

}  // namespace detail

// glibc answers _SC_NPROCESSORS_ONLN with a read of
// /sys/devices/system/cpu/online, and this query reads the same file.  The
// count is not a set, so it has no cap.  One on failure, which is the
// conservative answer.
template <::fixy::fs::CtxAdmitsFs Ctx>
[[nodiscard]] inline std::size_t num_online_cpus(Ctx const& ctx) noexcept {
    return detail::read_online_cpu_count(detail::io_of(ctx), detail::block_of(ctx));
}

namespace detail {

// Reached when procfs is unreadable or malformed. Ask the kernel
// directly, and if even that fails assume every online CPU is
// available.
// The one system call of the fallback, the read of the affinity mask
// (fixy/os/GrantKey.h).
using affinity_query_atoms =
    ::fixy::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getaffinity>>;

template <class Ctx>
    requires CtxFitsAffinityQuery<Ctx>
[[nodiscard, gnu::cold]] inline CpuListRead allowed_cpus_fallback(Ctx const& ctx) noexcept {
    return cpus_of_affinity(
        io_of(ctx), block_of(ctx),
        ::fixy::sched::read_affinity(
            ctx, ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_getaffinity, affinity_query_atoms>())
            .ok());
}

}  // namespace detail

// The CPUs the calling thread may run on, as granted by whatever placed
// it. Procfs is the authoritative source and is consulted first. The file
// is the status of the calling thread. /proc/self/status gives the
// affinity of the main thread of the process, and the fallback below
// gives the affinity of the calling thread, so the two would not agree.
// The refusal CpuPastCapacity comes from a host with a CPU past the
// capacity of a mask, whose affinity no mask holds.
template <class Ctx>
    requires CtxFitsAffinityQuery<Ctx>
[[nodiscard]] inline CpuListRead allowed_cpus(Ctx const& ctx) noexcept {
    CpuListRead allowed = detail::read_allowed_cpus_of_thread(detail::io_of(ctx), detail::block_of(ctx));
    if (!allowed.is_ok_and([](::fixy::AffinityMask const& cpus) noexcept { return cpus.is_empty(); })) {
        return allowed;
    }
    return detail::allowed_cpus_fallback(ctx);
}

// The CPUs the kernel command line has withheld from the scheduler.
// Empty when no such argument was given.
template <::fixy::fs::CtxAdmitsFs Ctx>
[[nodiscard]] inline CpuListRead isolated_cpus(Ctx const& ctx) noexcept {
    return detail::read_isolated_cpus(detail::io_of(ctx), detail::block_of(ctx));
}

template <::fixy::fs::CtxAdmitsFs Ctx>
[[nodiscard]] inline CpuListRead smt_siblings(Ctx const& ctx, ::fixy::CpuIndex cpu) noexcept {
    return detail::read_smt_siblings(detail::io_of(ctx), detail::block_of(ctx), cpu);
}

// On a hybrid part the core-type file reads "Core" for a performance
// core and "Atom" for an efficiency core. A uniform part does not
// publish the file at all, and its absence counts as a performance
// core so that every CPU on such a host answers the same way.
template <::fixy::fs::CtxAdmitsFs Ctx>
[[nodiscard]] inline bool is_p_core(Ctx const& ctx, ::fixy::CpuIndex cpu) noexcept {
    return detail::read_is_p_core(detail::io_of(ctx), detail::block_of(ctx), cpu);
}

// The NUMA node nearest a device. The caller passes the sysfs path of
// that device's numa_node file. -1 when it cannot be read.
template <::fixy::fs::CtxAdmitsFs Ctx>
[[nodiscard]] inline int numa_node_of_device(Ctx const& ctx,
                                             ::foundation::os::AbsoluteCText sysfs_numa_node_path) noexcept {
    return detail::read_numa_node_of_device(detail::io_of(ctx), detail::block_of(ctx), sysfs_numa_node_path);
}

// Zero when the frequency driver publishes nothing for this CPU.
template <::fixy::fs::CtxAdmitsFs Ctx>
[[nodiscard]] inline std::uint64_t cpu_cur_freq_khz(Ctx const& ctx, ::fixy::CpuIndex cpu) noexcept {
    return detail::read_cpu_cur_freq_khz(detail::io_of(ctx), detail::block_of(ctx), cpu);
}

// Zero when the frequency driver publishes nothing for this CPU.
template <::fixy::fs::CtxAdmitsFs Ctx>
[[nodiscard]] inline std::uint64_t cpu_max_freq_khz(Ctx const& ctx, ::fixy::CpuIndex cpu) noexcept {
    return detail::read_cpu_max_freq_khz(detail::io_of(ctx), detail::block_of(ctx), cpu);
}

// No value when this task is allowed no CPU, or when allowed_cpus refuses
// the host with CpuPastCapacity.  Each case is unrecoverable and means the
// caller should refuse to start.  A NUMA hint of the selector reads the node
// of each CPU from topology.
template <class Ctx>
    requires CtxFitsAffinityQuery<Ctx>
[[nodiscard]] inline ::fixy::Option<::fixy::CpuIndex>
select_hot_cpu(Ctx const& ctx, TopologyRef topology, const CoreSelector& sel,
               ::fixy::AffinityMask const& exclude = ::fixy::AffinityMask{}) noexcept {
    CRUCIBLE_LET_ELSE(allowed, allowed_cpus(ctx).ok(), ::fixy::none);
    return detail::select_hot_cpu_of(detail::io_of(ctx), detail::block_of(ctx),
                                     ::fixy::side_as<side::AllowedCpus>(allowed), topology, sel,
                                     ::fixy::side_as<side::ExcludedCpus>(exclude));
}

// At most count companion CPUs for the supporting threads, from the CPUs
// that the calling thread may run on.  The CPUs on the same NUMA node of
// topology as the hot CPU are chosen first, and the hot CPU itself is never
// among them.  With no hot CPU, each allowed CPU can be a companion, in the
// order of the ids.  The refusal of allowed_cpus passes through.
// Complexity: the allowed CPUs times the CPUs of the host, with no sysfs
// read.
template <class Ctx>
    requires CtxFitsAffinityQuery<Ctx>
[[nodiscard]] inline CpuListRead select_warm_cpus(Ctx const& ctx, TopologyRef topology,
                                                  ::fixy::Option<::fixy::CpuIndex> hot_cpu,
                                                  ::fixy::ElementCount count) noexcept {
    return allowed_cpus(ctx).map([topology, &hot_cpu, count](::fixy::AffinityMask allowed) noexcept {
        return detail::select_warm_cpus_of(allowed, topology, hot_cpu, count);
    });
}

}  // namespace crucible::warden
