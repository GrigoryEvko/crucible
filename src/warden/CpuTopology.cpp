// The bodies of the CPU queries of crucible/warden/CpuTopology.h.
//
// Each body reads sysfs or procfs.  A gate of the header checks the context
// of the caller and then calls the body here, so no includer compiles a
// body.

#include <crucible/warden/CpuTopology.h>

#include <foundation/os/File.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>

namespace crucible::warden::detail {

namespace {

// The capacity of the text of one file of sysfs or procfs.  The status of
// a thread on a host of 8192 CPUs, the largest CONFIG_NR_CPUS of a
// distribution kernel, fits it.
constexpr std::size_t kSmallFileCapacity = 16384;

using SmallFileText = ::fixy::FixedText<kSmallFileCapacity>;

// The capacity of the path of one file of sysfs.
using SysfsPath = ::foundation::os::AbsolutePathText<128>;
using ::foundation::os::AbsoluteCText;

using AffinityMask = ::foundation::algebra::lattices::AffinityMask;
using ::fixy::CpuIndex;
using ::fixy::topology::CpuListRead;
using ::fixy::topology::CpuPastCapacity;

// The node of a CPU in the topology, or no value for a CPU that the topology
// holds on no node.
[[nodiscard]] ::fixy::Option<::fixy::topology::NumaNodeId> node_of_cpu(TopologyRef topology, CpuIndex cpu) noexcept {
    return (*topology).numa_node_of_cpu(cpu);
}

// The mask of one CPU of a walk of a mask, which names no CPU past the mask.
[[nodiscard]] AffinityMask mask_of_walked(CpuIndex cpu) noexcept {
    return ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(AffinityMask{});
}

// The set of a read of a CPU list, or the empty set for the refusal of a
// CPU past the capacity of a mask.  The choice of a CPU reads the lists of
// the siblings and of the isolated CPUs only after allowed_cpus read the
// host, and allowed_cpus refuses a host with such a CPU first.  So the
// choice reads such a refusal as no fact.
[[nodiscard]] AffinityMask cpus_or_none(CpuListRead read) noexcept { return std::move(read).value_or(AffinityMask{}); }

// The characters of text with no newline or carriage return at its end.
// Complexity: linear in the size of text.
[[nodiscard]] constexpr ::fixy::TextView trim_line_end(::fixy::TextView text) noexcept {
    std::size_t end = 0;
    std::size_t position = 0;
    for (char const character : text) {
        ++position;
        if (character != '\n' && character != '\r') {
            end = position;
        }
    }
    return text_prefix(text, end);
}

// The unsigned number of the text of a file, or zero when the text holds
// no such number.
[[nodiscard]] constexpr std::uint64_t parse_file_number(::fixy::TextView text) noexcept {
    return ::fixy::parse<std::uint64_t>(trim_line_end(text)).value_or(0);
}

// Reads the file at path into text.  True when the read succeeded and the
// file fits the text.  A file that fills the text has lost its end, so it
// reads as unreadable.  On a false answer the text holds no character.
[[nodiscard]] bool read_small_file(IO io, Block block, AbsoluteCText path, SmallFileText& text) noexcept {
    bool const is_read = ::foundation::os::read_file(io, block, path, text).is_ok();
    if (!is_read || text.size() == kSmallFileCapacity) {
        text.clear();
        return false;
    }
    return true;
}

// Reads the file leaf of the sysfs directory of one CPU into text, as
// read_small_file does.  A path that does not fit reads as unreadable.
[[nodiscard]] bool read_cpu_file(IO io, Block block, CpuIndex cpu, ::fixy::TextView leaf,
                                 SmallFileText& text) noexcept {
    text.clear();
    SysfsPath path{"/sys/devices/system/cpu/cpu"};
    if (path.append_decimal(std::uint64_t{cpu.raw()}).is_err() || path.append(leaf).is_err()) {
        return false;
    }
    return read_small_file(io, block, path.c_text(), text);
}

// The CPU list of the file at path, or the empty set when the file is
// unreadable or holds no such list.
[[nodiscard]] CpuListRead read_cpulist_file(IO io, Block block, AbsoluteCText path) noexcept {
    SmallFileText text{};
    if (!read_small_file(io, block, path, text)) {
        return AffinityMask{};
    }
    return ::fixy::topology::parse_cpu_list(trim_line_end(text.view()));
}

}  // namespace

// The count sums the widths of the entries of the list, so a host with more
// CPUs than a mask holds still gets its count.
std::size_t read_online_cpu_count(IO io, Block block) noexcept {
    SmallFileText text{};
    if (!read_small_file(io, block, "/sys/devices/system/cpu/online", text)) {
        return 1;
    }
    std::size_t count = 0;
    bool const is_list = ::fixy::topology::walk_cpu_list(
        trim_line_end(text.view()), [&count](std::uint32_t first, std::uint32_t last) noexcept {
            count = ::fixy::saturating_add(count, std::size_t{last - first} + 1);
            return true;
        });
    return is_list && count > 0 ? count : 1;
}

CpuListRead read_allowed_cpus_of_thread(IO io, Block block) noexcept {
    SmallFileText status{};
    if (!read_small_file(io, block, "/proc/thread-self/status", status)) {
        return AffinityMask{};
    }
    return ::fixy::topology::parse_cpus_allowed_list(status.view());
}

// A host with more online CPUs than a mask holds gives the refusal, with the
// first CPU that no mask names.
CpuListRead cpus_of_affinity(IO io, Block block, ::fixy::Option<AffinityMask> mask) noexcept {
    for (AffinityMask const& each : mask) {
        if (!each.is_empty()) {
            return each;
        }
    }
    std::size_t const online = read_online_cpu_count(io, block);
    if (online > ::foundation::algebra::lattices::cpu_capacity) {
        return ::fixy::err(CpuPastCapacity{.cpu = CpuIndex{AffinityMask::kEndCore}});
    }
    return AffinityMask::range(0, ::fixy::wrapping_narrow<std::uint16_t>(online - 1));
}

CpuListRead read_isolated_cpus(IO io, Block block) noexcept {
    return read_cpulist_file(io, block, "/sys/devices/system/cpu/isolated");
}

CpuListRead read_smt_siblings(IO io, Block block, CpuIndex cpu) noexcept {
    SmallFileText text{};
    if (!read_cpu_file(io, block, cpu, "/topology/thread_siblings_list", text)) {
        return AffinityMask{};
    }
    return ::fixy::topology::parse_cpu_list(trim_line_end(text.view()));
}

bool read_is_p_core(IO io, Block block, CpuIndex cpu) noexcept {
    SmallFileText text{};
    if (!read_cpu_file(io, block, cpu, "/topology/core_type", text) || text.size() == 0) {
        return true;
    }
    return ::fixy::find(text.view(), ::fixy::TextView{"Core"}).is_some();
}

int read_numa_node_of_device(IO io, Block block, AbsoluteCText sysfs_numa_node_path) noexcept {
    SmallFileText text{};
    if (!read_small_file(io, block, sysfs_numa_node_path, text)) {
        return -1;
    }
    return ::fixy::parse<int>(trim_line_end(text.view()))
        .map([](int node) noexcept { return node < 0 ? -1 : node; })
        .value_or(-1);
}

std::uint64_t read_cpu_cur_freq_khz(IO io, Block block, CpuIndex cpu) noexcept {
    SmallFileText text{};
    if (!read_cpu_file(io, block, cpu, "/cpufreq/scaling_cur_freq", text)) {
        return 0;
    }
    return parse_file_number(text.view());
}

std::uint64_t read_cpu_max_freq_khz(IO io, Block block, CpuIndex cpu) noexcept {
    SmallFileText text{};
    if (!read_cpu_file(io, block, cpu, "/cpufreq/cpuinfo_max_freq", text)) {
        return 0;
    }
    return parse_file_number(text.view());
}

::fixy::Option<CpuIndex> select_hot_cpu_of(IO io, Block block,
                                           ::fixy::Side<side::AllowedCpus, AffinityMask> const& allowed,
                                           TopologyRef topology, CoreSelector const& sel,
                                           ::fixy::Side<side::ExcludedCpus, AffinityMask> const& exclude) noexcept {
    // The bonuses are multiplied by this before the CPU index is
    // subtracted, so the index can only break ties between equal
    // bonuses and never outweigh one. The scale is the capacity of a
    // mask, so each CPU index is less than it.
    constexpr std::int64_t kScoreScale = std::int64_t{AffinityMask::kEndCore};

    if (allowed.value().is_empty()) return ::fixy::none;

    for (CpuIndex const asked : sel.explicit_cpu) {
        if (allowed.value().holds(asked)) return ::fixy::some(asked);
    }

    auto try_pool = [&](AffinityMask const& pool) noexcept -> ::fixy::Option<CpuIndex> {
        // The starting score is the lowest representable one so that a
        // candidate scoring below zero, which the first CPU does under
        // its penalty, is still chosen when it is the only one here.
        ::fixy::Option<CpuIndex> best{};
        std::int64_t best_score = ::fixy::min_of<std::int64_t>;
        for (CpuIndex const c : pool) {
            if (exclude.value().holds(c)) continue;
            if (sel.avoid_smt_sibling) {
                bool clash = false;
                for (CpuIndex const s : cpus_or_none(read_smt_siblings(io, block, c))) {
                    if (s != c && exclude.value().holds(s)) {
                        clash = true;
                        break;
                    }
                }
                if (clash) continue;
            }
            std::int64_t score = 0;
            if (sel.prefer_p_core && read_is_p_core(io, block, c)) score += 4;
            // A CPU that no node of the topology holds is on no node.  The
            // lookup is O(CPUs of the host).
            bool const is_on_hinted_node =
                sel.numa_hint.is_some_and([topology, c](::fixy::topology::NumaNodeId hint) noexcept {
                    return node_of_cpu(topology, c).is_some_and([hint](::fixy::topology::NumaNodeId node) noexcept {
                        return node == hint;
                    });
                });
            if (is_on_hinted_node) score += 2;
            // The penalties are sized against the performance-core
            // bonus above. The larger one outweighs it, so any other
            // CPU beats the first one. The smaller one cancels it, so
            // the sibling loses to an unrelated performance core but
            // still beats an unrelated efficiency core.
            if (sel.avoid_cpu0) {
                if (c == CpuIndex{0}) {
                    score -= 8;
                } else if (cpus_or_none(read_smt_siblings(io, block, c)).holds(CpuIndex{0})) {
                    score -= 4;
                }
            }
            // Between equal scores the lowest index wins, which keeps
            // the choice stable from run to run.
            score = score * kScoreScale - std::int64_t{c.raw()};
            if (score > best_score) {
                best_score = score;
                best = ::fixy::some(c);
            }
        }
        return best;
    };

    // The isolated CPUs that the task may run on come first.
    if (sel.prefer_isolcpu) {
        AffinityMask const preferred =
            ::fixy::AffinityLattice::meet(allowed.value(), cpus_or_none(read_isolated_cpus(io, block)));
        if (!preferred.is_empty()) {
            ::fixy::Option<CpuIndex> pick = try_pool(preferred);
            if (pick.is_some()) return pick;
        }
    }
    ::fixy::Option<CpuIndex> pick = try_pool(allowed.value());
    if (pick.is_some()) return pick;
    for (CpuIndex const c : allowed.value())
        if (!exclude.value().holds(c)) return ::fixy::some(c);
    return ::fixy::none;
}

AffinityMask select_warm_cpus_of(AffinityMask const& allowed, TopologyRef topology, ::fixy::Option<CpuIndex> hot_cpu,
                                 ::fixy::ElementCount count) noexcept {
    // The node of the hot CPU, or no value with no hot CPU or for a CPU that
    // the topology holds on no node.
    ::fixy::Option<::fixy::topology::NumaNodeId> const hot_node = hot_cpu.match(
        [topology](CpuIndex const cpu) noexcept -> ::fixy::Option<::fixy::topology::NumaNodeId> {
            return node_of_cpu(topology, cpu);
        },
        [] noexcept -> ::fixy::Option<::fixy::topology::NumaNodeId> { return ::fixy::none; });

    AffinityMask same_numa{};
    AffinityMask other{};
    for (CpuIndex const c : allowed) {
        bool const is_hot_cpu = hot_cpu.is_some_and([c](CpuIndex const& cpu) noexcept { return cpu == c; });
        if (is_hot_cpu) continue;
        bool const is_on_hot_node = hot_node.is_some_and([topology, c](::fixy::topology::NumaNodeId hot) noexcept {
            return node_of_cpu(topology, c).is_some_and([hot](::fixy::topology::NumaNodeId node) noexcept {
                return node == hot;
            });
        });
        AffinityMask& pool = is_on_hot_node ? same_numa : other;
        pool = ::fixy::AffinityLattice::join(pool, mask_of_walked(c));
    }
    AffinityMask chosen{};
    std::size_t const wanted = count.raw();
    std::size_t chosen_count = 0;
    auto choose_from = [&chosen, &chosen_count, wanted](AffinityMask const& pool) noexcept {
        for (CpuIndex const c : pool) {
            if (chosen_count >= wanted) return;
            chosen = ::fixy::AffinityLattice::join(chosen, mask_of_walked(c));
            ++chosen_count;
        }
    };
    choose_from(same_numa);
    choose_from(other);
    return chosen;
}

}  // namespace crucible::warden::detail
