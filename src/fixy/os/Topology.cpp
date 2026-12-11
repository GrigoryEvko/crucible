#include <fixy/os/Topology.h>

#include <fixy/atoms/Syscall.h>
#include <fixy/os/GrantKey.h>
#include <foundation/NoObject.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
#include <foundation/os/PathText.h>
#include <foundation/os/Syscall.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

// The probe of the topology.  It runs one time for each process, so this file
// is the one place that compiles it, and an includer of Topology.h compiles
// none of the reads.
//
// Reads
//   The probe reads each file of sysfs and of /proc through the file door
//   foundation::os::read_file, and it lists each directory through the
//   directory door foundation::os::for_each_entry.  The two doors take the
//   tags IO and Block of the context of the load, and each path of the probe
//   holds the two tags, so each read gives them.  It reads the affinity of
//   the process with the raw system call primitive.  Each read gives a Result,
//   and an error keeps the fallback of the fact that the read gives.  No read
//   throws, so the probe has no handler of an exception.  The groups and the
//   nodes live in HeapArrays of the allocation door, with the tag Alloc of the
//   context, and a failed allocation ends the process, as each failed
//   allocation of the tree does.
//
// CPUs and nodes
//   A set of CPUs is an AffinityMask, so the probe reads a CPU id from 0 to
//   AffinityMask::kMaxCore.  A CPU directory past it refuses the tree with
//   the source CpuPastCapacity, and a list of a cache or of a node that names
//   a CPU past it reads as a file that is not there.  A node id is a concrete
//   NumaNodeId, from 0 to 253, and a node directory past it refuses the tree
//   with the source NodePastCapacity.  A refused tree keeps the fallback
//   values, and no fact of it is cut.
//
// CPUs of the process
//   Linux keeps an affinity mask for each thread, and no mask for the
//   process.  The count of the CPUs of the process is the count of the mask
//   of the thread group leader when the library loads, before main.  No
//   thread of the program can pin itself before that read, so a later pin of
//   a thread, the leader too, does not change the count.  A launcher such as
//   taskset sets the mask that the read gives.
//
//   The kernel clips the mask of each task to the effective CPUs of its
//   cpuset, so the probe reads no file of the cpuset.  The probe reads no CPU
//   quota of the cgroup (cpu.max), so a quota does not make the count
//   smaller.  The read runs one time for each library that links the probe,
//   in a constructor of priority 102, after the start-up check of the kernel
//   floor at 101.  A child of fork keeps the count of its parent, as it keeps
//   each other fact of a topology that the parent probed.
//
// Parse
//   The parsers below read a number as std::from_chars reads it: an optional
//   minus sign for a signed number and one or more decimal digits, with no
//   other sign.  A number that leaves the range of its type is no number.
//
// Packages
//   A package is a socket.  sysfs gives each CPU the id of its package in
//   topology/physical_package_id.  A CPU with no such file, or with a
//   negative id, is in the package 0, as on a kernel with no package
//   topology.  The count of the cores gives each package its threads and its
//   cores.  The first CPU of an L3 group gives the package of the group, and
//   the probe reads the package of each other CPU of the group too.  A NUMA
//   node counts one time for each package that one of its CPUs names.  A
//   tree that names no NUMA node reads as one node, so each package then has
//   one node.  These facts refuse the packages: a CPU with no core id, more
//   than package_capacity packages, an L3 group whose CPUs name two
//   packages, and a CPU of a group or of a node whose package no CPU of the
//   probe names.  A refused probe gives no package, so a caller never reads
//   the facts of a socket that sysfs does not give.

namespace fixy::topology {

namespace topology_detail {

namespace {

namespace base_core = ::foundation::core;
namespace os_door = ::foundation::os;
using ::foundation::algebra::lattices::AffinityLattice;

// A number at the start of a text (the parse).  used is the count of the
// characters that the number takes.
struct ParsedInt {
    bool is_number = false;
    int value = 0;
    std::size_t used = 0;
};

struct ParsedSize {
    bool is_number = false;
    std::size_t value = 0;
};

// The decimal digits at the start of text, after the sign at position.  The
// magnitude saturates, so a caller sees a value that leaves its range.
struct Digits {
    std::size_t end = 0;
    std::uint64_t magnitude = 0;
    bool is_too_large = false;
};

[[nodiscard]] Digits read_digits(std::string_view text, std::size_t position) noexcept {
    Digits digits{.end = position};
    while (digits.end < text.size() && text[digits.end] >= '0' && text[digits.end] <= '9') {
        auto const digit = static_cast<std::uint64_t>(text[digits.end] - '0');
        std::uint64_t scaled = 0;
        if (__builtin_mul_overflow(digits.magnitude, std::uint64_t{10}, &scaled)
            || __builtin_add_overflow(scaled, digit, &digits.magnitude)) {
            digits.is_too_large = true;
            digits.magnitude = ~std::uint64_t{0};
        }
        ++digits.end;
    }
    return digits;
}

[[nodiscard]] ParsedInt parse_leading_int(std::string_view text) noexcept {
    bool const is_negative = !text.empty() && text[0] == '-';
    std::size_t const first_digit = is_negative ? 1 : 0;
    Digits const digits = read_digits(text, first_digit);
    if (digits.end == first_digit || digits.is_too_large) return ParsedInt{};
    constexpr auto kLargest = static_cast<std::uint64_t>(__INT_MAX__);
    if (digits.magnitude > (is_negative ? kLargest + 1 : kLargest)) return ParsedInt{};
    std::int64_t const signed_value =
        is_negative ? -static_cast<std::int64_t>(digits.magnitude) : static_cast<std::int64_t>(digits.magnitude);
    return ParsedInt{.is_number = true, .value = static_cast<int>(signed_value), .used = digits.end};
}

[[nodiscard]] ParsedSize parse_leading_size(std::string_view text) noexcept {
    Digits const digits = read_digits(text, 0);
    if (digits.end == 0 || digits.is_too_large) return ParsedSize{};
    return ParsedSize{.is_number = true, .value = static_cast<std::size_t>(digits.magnitude)};
}

// The characters of text after its first count characters.  The caller
// checked that count is at most the size of text, so the probe calls no
// substr, which can throw.
[[nodiscard]] std::string_view tail_of(std::string_view text, std::size_t count) noexcept {
    text.remove_prefix(count);
    return text;
}

// The characters of a TextView of the base, for the parsers above.
[[nodiscard]] std::string_view view_of(base_core::TextView text) noexcept {
    return {base_core::detail::text_first_(text), text.size()};
}

// The characters of a text of the parsers as a TextView of the base, for
// the searches of the Region family, which call no function of the C
// library.
[[nodiscard]] base_core::TextView text_of(std::string_view text) noexcept {
    return base_core::mint_foreign_text(text.data(), base_core::ElementCount{text.size()}).characters();
}

// The core of a CPU id, or no value for an id that no AffinityMask holds.
[[nodiscard]] base_core::Option<std::uint16_t> core_of(int id) noexcept {
    if (id < 0 || id > AffinityMask::kMaxCore) return base_core::none;
    return base_core::narrow<std::uint16_t>(id);
}

[[nodiscard]] std::size_t size_of_suffixed(std::string_view text) noexcept {
    if (text.empty()) return 0;
    std::size_t multiplier = 1;
    std::string_view digits = text;
    char const suffix = static_cast<char>(text.back() | 0x20);  // the lowercase letter
    if (suffix == 'k' || suffix == 'm' || suffix == 'g') {
        multiplier = suffix == 'k' ? std::size_t{1} << 10 : suffix == 'm' ? std::size_t{1} << 20 : std::size_t{1} << 30;
        digits.remove_suffix(1);
    }
    ParsedSize const parsed = parse_leading_size(digits);
    if (!parsed.is_number) return 0;
    std::size_t bytes = 0;
    if (__builtin_mul_overflow(parsed.value, multiplier, &bytes)) return ~std::size_t{0};
    return bytes;
}

// The set of a CPU list, or no value for a malformed list, a range whose last
// CPU comes before its first, and a CPU past the last core of a mask.
// Complexity: linear in the characters and in the cores of each range.
[[nodiscard]] base_core::Option<AffinityMask> cpus_of_list(std::string_view text) noexcept {
    AffinityMask cpus{};
    std::size_t position = 0;
    while (position < text.size()) {
        while (position < text.size() && (text[position] == ' ' || text[position] == ',')) {
            ++position;
        }
        if (position >= text.size()) break;
        ParsedInt const first = parse_leading_int(tail_of(text, position));
        if (!first.is_number) return base_core::none;
        position += first.used;
        ParsedInt last = first;
        if (position < text.size() && text[position] == '-') {
            ++position;
            last = parse_leading_int(tail_of(text, position));
            if (!last.is_number) return base_core::none;
            position += last.used;
        }
        base_core::Option<std::uint16_t> first_core = core_of(first.value);
        base_core::Option<std::uint16_t> last_core = core_of(last.value);
        if (first_core.is_none() || last_core.is_none() || last.value < first.value) return base_core::none;
        cpus = AffinityLattice::join(
            cpus, AffinityMask::range(std::move(first_core).value_or(0), std::move(last_core).value_or(0)));
    }
    return base_core::Option<AffinityMask>::some(cpus);
}

// The distance row of a text, or no value for a malformed text, a number
// past one byte, and more numbers than a row holds.
[[nodiscard]] base_core::Option<NumaDistanceRow> distance_row_of(std::string_view text) noexcept {
    NumaDistanceRow row{};
    std::size_t position = 0;
    while (position < text.size()) {
        while (position < text.size() && (text[position] == ' ' || text[position] == '\t')) {
            ++position;
        }
        if (position >= text.size()) break;
        ParsedInt const parsed = parse_leading_int(tail_of(text, position));
        if (!parsed.is_number) return base_core::none;
        position += parsed.used;
        base_core::Option<std::uint8_t> distance = base_core::narrow<std::uint8_t>(parsed.value);
        if (distance.is_none()) return base_core::none;
        if (row.append(NumaDistance{std::move(distance).value_or(0)}).is_err()) return base_core::none;
    }
    return base_core::Option<NumaDistanceRow>::some(row);
}

}  // namespace

std::size_t parse_size_suffix_(TextView text) noexcept { return size_of_suffixed(view_of(text)); }

Option<AffinityMask> parse_cpu_list_(TextView text) noexcept { return cpus_of_list(view_of(text)); }

Option<NumaDistanceRow> parse_distance_row_(TextView text) noexcept { return distance_row_of(view_of(text)); }

// The count of the CPUs of the process at load time.  Its body is below.
[[nodiscard]] static std::size_t probe_process_cpu_count_() noexcept;

}  // namespace topology_detail

namespace detail {

// The one source of the keys of getpid and sched_getaffinity with no context.
// The count of the CPUs of the process runs before main, in a constructor of
// the library, and no context exists there.  GrantKey of fixy/os/GrantKey.h
// names this class as a friend, and the class makes only these two keys.
// Its one friend is the probe of the count, and the class is in this file
// only, so no other code reaches the keys.  No object of the class exists.
class LoadProbeKey final : ::foundation::NoObject<LoadProbeKey> {
    friend std::size_t topology_detail::probe_process_cpu_count_() noexcept;

    [[nodiscard]] static constexpr ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::getpid> make_leader_() noexcept {
        return ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::getpid>{};
    }
    [[nodiscard]] static constexpr ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::sched_getaffinity>
    make_affinity_() noexcept {
        return ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::sched_getaffinity>{};
    }
};

}  // namespace detail

namespace topology_detail {

namespace {

// The longest path that the probe builds: the root of the tree and a path of
// sysfs under it.  A longer path reads as a file that is not there.
constexpr std::size_t kPathCapacity = 1024;

// The longest value file that the probe reads.  The kernel gives at most one
// page for a value of sysfs.
constexpr std::size_t kValueCapacity = 4096;

// The bytes of /proc/cpuinfo that the probe reads.  The block of the first
// CPU holds the vendor and the model, and it is much shorter.
constexpr std::size_t kCpuInfoCapacity = 16384;

// The words of the affinity mask: 1024 CPUs, the size of cpu_set_t of the C
// library, so the count agrees with CPU_COUNT of sched_getaffinity(3).
constexpr std::size_t kAffinityWords = 16;

// The page size when the auxiliary vector does not give it.
constexpr std::size_t kFallbackPageSize = 4096;

// The distance from a node to itself and to each other node, as the kernel
// writes a node with no table of the firmware.
constexpr NumaDistance kLocalDistance{10};
constexpr NumaDistance kRemoteDistance{20};

using Path = os_door::AbsolutePathText<kPathCapacity>;

// The tags of the context of the load, which each read of the probe gives to
// the file door and the directory door, and the tag of the storage.
using IO = ::foundation::effects::cap::IO;
using Block = ::foundation::effects::cap::Block;
using Alloc = ::foundation::effects::cap::Alloc;

// A path that the probe builds piece by piece, with the tags of the context
// of the load that a read of the path gives to the doors.  A copy keeps the
// tags, so each path under a root reads with the tags of the root.  A piece
// that does not fit makes the path partial, and a partial path reads as a
// file that is not there.
class PathBuilder {
public:
    // The path starts as "/", so the first character of root must be that
    // slash.  A relative root reads the current directory, so the path of
    // such a root is not whole.
    PathBuilder(IO io, Block block, base_core::TextView root) noexcept : io_{io}, block_{block} {
        bool is_first = true;
        for (char const character : root) {
            if (is_first) {
                is_whole_ = character == '/';
                is_first = false;
                continue;
            }
            is_whole_ = is_whole_ && path_.append(character).is_ok();
        }
        is_whole_ = is_whole_ && !is_first;
    }

    // Appends a string literal of the probe, or the name of an entry that a
    // listing gave.
    PathBuilder& add(base_core::CText text) noexcept {
        is_whole_ = is_whole_ && path_.append(text).is_ok();
        return *this;
    }

    PathBuilder& add_number(std::uint32_t value) noexcept {
        is_whole_ = is_whole_ && path_.append_decimal(std::uint64_t{value}).is_ok();
        return *this;
    }

    [[nodiscard]] bool is_whole() const noexcept { return is_whole_; }
    [[nodiscard]] Path const& path() const noexcept { return path_; }
    [[nodiscard]] IO io() const noexcept { return io_; }
    [[nodiscard]] Block block() const noexcept { return block_; }

private:
    [[no_unique_address]] IO io_;
    [[no_unique_address]] Block block_;
    Path path_{};
    bool is_whole_ = true;
};

// The text of one value file of sysfs, as the probe read it before the
// doors: each line joined to the line before it with one space, as a loop
// of std::getline joins them, and the white space at the end removed.
// Empty when the read fails.
class Value {
public:
    [[nodiscard]] std::string_view text() const& noexcept {
        return {base_core::detail::text_first_(bytes_.view()), size_};
    }
    std::string_view text() const&& = delete("the text of a temporary Value points into an object that the full "
                                             "expression ends");

    // Reads the file at the whole path file into the value, with the tags of
    // the path.  Complexity: linear in the bytes of the file.
    void read(PathBuilder const& file) noexcept {
        if (os_door::read_file(file.io(), file.block(), file.path().c_text(), bytes_).is_err()) return;
        char* const bytes = base_core::detail::text_bytes_(bytes_);
        std::size_t const count = bytes_.size();
        std::size_t joined = 0;
        std::size_t start = 0;
        while (start < count) {
            std::size_t end = start;
            while (end < count && bytes[end] != '\n') {
                ++end;
            }
            if (joined != 0) {
                bytes[joined] = ' ';
                ++joined;
            }
            for (std::size_t index = start; index < end; ++index) {
                bytes[joined] = bytes[index];
                ++joined;
            }
            start = end + 1;
        }
        while (joined > 0
               && (bytes[joined - 1] == '\n' || bytes[joined - 1] == ' ' || bytes[joined - 1] == '\t'
                   || bytes[joined - 1] == '\r')) {
            --joined;
        }
        size_ = joined;
    }

private:
    base_core::FixedText<kValueCapacity> bytes_{};
    std::size_t size_ = 0;
};

[[nodiscard]] Value read_value(PathBuilder const& builder) noexcept {
    Value value{};
    if (builder.is_whole()) value.read(builder);
    return value;
}

// The id of an entry whose name is prefix and then decimal digits, as the
// probe read it before the doors: each character after the prefix is a
// digit, and the id is zero or more.  No value for each other name.
[[nodiscard]] base_core::Option<int> id_of_entry(base_core::CText name, std::string_view prefix) noexcept {
    std::string_view const text = view_of(name.view());
    if (text.size() <= prefix.size() || !text.starts_with(prefix)) return base_core::none;
    std::string_view const tail = tail_of(text, prefix.size());
    ParsedInt const parsed = parse_leading_int(tail);
    if (!parsed.is_number || parsed.used != tail.size() || parsed.value < 0) return base_core::none;
    return base_core::Option<int>::some(parsed.value);
}

// Why the entries of a CPU directory give no set: the listing failed, or an
// entry names a CPU at or past cpu_capacity.
enum class CpuListingRefusal : std::uint8_t {
    Unlisted,
    CpuPastCapacity,
};

// The CPUs of the entries of a directory whose names are "cpu" and then an
// id, as a set.  Unlisted when the listing fails, as the probe gave no entry
// when a walk of std::filesystem threw.  CpuPastCapacity for an id that no
// mask can name.  Complexity: linear in the entries.
[[nodiscard]] base_core::Result<AffinityMask, CpuListingRefusal> numbered_cpus(PathBuilder const& directory) noexcept {
    if (!directory.is_whole()) return base_core::err(CpuListingRefusal::Unlisted);
    AffinityMask ids{};
    bool is_past_the_mask = false;
    auto visit_entry = [&ids, &is_past_the_mask](base_core::CText name) noexcept {
        for (int const id : id_of_entry(name, "cpu")) {
            base_core::Option<std::uint16_t> const core = core_of(id);
            is_past_the_mask = core.is_none();
            for (std::uint16_t const in_mask : core) {
                ids = AffinityLattice::join(ids, AffinityMask::single(in_mask));
            }
        }
        return is_past_the_mask ? os_door::Visit::stop : os_door::Visit::proceed;
    };
    bool const is_listed =
        os_door::for_each_entry(directory.io(), directory.block(), directory.path().c_text(), visit_entry).is_ok();
    if (is_past_the_mask) return base_core::err(CpuListingRefusal::CpuPastCapacity);
    if (!is_listed) return base_core::err(CpuListingRefusal::Unlisted);
    return ids;
}

// The numbers of the NUMA nodes of a node directory, in ascending order.
using NodeNumbers = base_core::FixedList<std::uint8_t, numa_node_capacity>;

// Why the entries of a node directory give no list: the listing failed, or an
// entry names a node at or past numa_node_capacity, which no NumaNodeId holds
// (254 and 255 are None and Any).
enum class NodeListingRefusal : std::uint8_t {
    Unlisted,
    NodePastCapacity,
};

// The numbers of the entries of a directory whose names are "node" and then a
// number, in ascending order.  Unlisted when the listing fails.
// NodePastCapacity for a number that no NumaNodeId holds, so no id is cut.
// Complexity: linear in the entries times the nodes.
[[nodiscard]] base_core::Result<NodeNumbers, NodeListingRefusal> numbered_nodes(PathBuilder const& directory) noexcept {
    if (!directory.is_whole()) return base_core::err(NodeListingRefusal::Unlisted);
    NodeNumbers numbers{};
    bool is_past_capacity = false;
    auto visit_entry = [&numbers, &is_past_capacity](base_core::CText name) noexcept {
        for (int const id : id_of_entry(name, "node")) {
            base_core::Option<std::uint8_t> number = base_core::narrow<std::uint8_t>(id);
            is_past_capacity = number.is_none() || id >= int{numa_node_capacity};
            if (is_past_capacity) break;
            std::uint8_t const node = std::move(number).value_or(0);
            std::size_t position = 0;
            for (std::uint8_t const held : numbers.view()) {
                if (held >= node) break;
                ++position;
            }
            // Each number is below numa_node_capacity and the list holds each
            // number one time, so the list has room and the position fits.
            bool const is_inserted = base_core::Index<numa_node_capacity>::check(position).match(
                [&numbers, node](base_core::Index<numa_node_capacity> at) noexcept {
                    return numbers.insert(at, node).is_ok();
                },
                [] noexcept { return false; });
            CRUCIBLE_FATAL_INVARIANT(is_inserted);
        }
        return is_past_capacity ? os_door::Visit::stop : os_door::Visit::proceed;
    };
    bool const is_listed =
        os_door::for_each_entry(directory.io(), directory.block(), directory.path().c_text(), visit_entry).is_ok();
    if (is_past_capacity) return base_core::err(NodeListingRefusal::NodePastCapacity);
    if (!is_listed) return base_core::err(NodeListingRefusal::Unlisted);
    return numbers;
}

// The CPUs that the kernel reports ONLINE, from the CPU directory of the tree.
//
// The CPU directory holds entries such as "cpufreq" and "cpuidle" beside the
// entries of the CPUs, so only "cpu" and then digits counts.
//
// A `cpuN` directory survives the CPU going offline, and only `cpuN/online`
// flips to 0, so the directory alone counts hardware that the process can
// never run on.  Each other sysfs source that this file reads (node
// `cpulist`, cache `shared_cpu_list`) reports online CPUs only, and a mix of
// the two sets makes `num_smt_threads()` disagree with the union of
// `cores_on_node()`.
//
// Measured on the bench host with cores 280-287 offlined for SMT isolation:
// 384 `cpuN` directories against 376 CPUs in the two node cpulists.  A
// caller that sizes a per-CPU array or a thread pool from the larger number
// reserves for eight CPUs that cannot be scheduled on, and a scheduler that
// pins by index can pick one of them.
//
// `cpu0` ships no `online` file on most kernels, because it cannot be
// offlined, and a kernel built without CPU hotplug ships none at all.  A file
// that the probe cannot read therefore reads as online.  That is the
// fail-open direction, and it keeps this probe working on those kernels.
//
// No value for a tree that names a CPU at or past cpu_capacity.  A tree that
// does not list gives the empty set.
[[nodiscard]] base_core::Option<AffinityMask> enumerate_cpus_(PathBuilder const& root) noexcept {
    base_core::Result<AffinityMask, CpuListingRefusal> numbered =
        numbered_cpus(PathBuilder{root}.add("/devices/system/cpu"));
    bool const is_past_capacity = numbered.err().is_some_and(
        [](CpuListingRefusal refusal) noexcept { return refusal == CpuListingRefusal::CpuPastCapacity; });
    if (is_past_capacity) return base_core::none;
    AffinityMask const listed = std::move(numbered).value_or(AffinityMask{});
    AffinityMask cpus{};
    for (CpuIndex const cpu : listed) {
        Value const online =
            read_value(PathBuilder{root}.add("/devices/system/cpu/cpu").add_number(cpu.raw()).add("/online"));
        if (online.text() == "0") continue;
        cpus = AffinityLattice::join(cpus, ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(AffinityMask{}));
    }
    return base_core::Option<AffinityMask>::some(cpus);
}

}  // namespace

// The count of the CPUs in the affinity mask of the thread group leader, as
// CPU_COUNT gives it after sched_getaffinity(2) (the CPUs of the process).
// The id of the process is the thread id of its leader.  Zero when the call
// fails, which the caller reads as "use the count of the online CPUs".  The
// raw getpid takes no tag of Nondet: the id only names the process to
// sched_getaffinity, and only the count of the CPUs of the mask leaves the
// probe.  The keys of the two calls come from LoadProbeKey, because the probe
// runs before main with no context.  The function is a friend of LoadProbeKey,
// so it is outside the unnamed namespace, with internal linkage.
static std::size_t probe_process_cpu_count_() noexcept {
    using ::fixy::topology::detail::LoadProbeKey;
    long const leader = os_door::raw_syscall(::fixy::granted_call(LoadProbeKey::make_leader_()));
    std::uint64_t mask[kAffinityWords]{};
    return os_door::result_of(os_door::raw_syscall(::fixy::granted_call(LoadProbeKey::make_affinity_()), leader,
                                                   sizeof mask, static_cast<void const*>(mask)))
        .match(
            [&mask](std::uint64_t) {
                // Each step clears the lowest set bit, so the count of the
                // steps is the count of the CPUs, with no call of libgcc.
                std::size_t count = 0;
                for (std::uint64_t word : mask) {
                    while (word != 0) {
                        word &= word - 1;
                        ++count;
                    }
                }
                return count;
            },
            [](os_door::Errno) { return std::size_t{0}; });
}

namespace {

// The count of the CPUs of the process (the CPUs of the process).  The
// constructor below writes it one time, before main, and no code writes it
// after that.  Each read comes after the write: the thread of the read starts
// after main starts, or it reaches the library through the dlopen that ran
// the write.  So the read needs no atomic.  Zero when the read failed.
constinit std::size_t process_cpu_count_at_load = 0;

// The read of the CPUs of the process.  The priority 102 comes after the
// start-up check of the kernel floor (101), so the raw calls run on a kernel
// that the check admitted, and before each constructor with no priority.
[[gnu::constructor(102)]] void record_process_cpu_count() noexcept {
    process_cpu_count_at_load = probe_process_cpu_count_();
}

// The count of the online CPUs of the host, from the list of the kernel, as
// get_nprocs(3) of the C library reads it.  It reads /sys of the host and not
// the tree of a test, as the count of the standard library that the probe
// read before.  Zero when the list cannot be read, or when it names a CPU
// past the last core of a mask.
[[nodiscard]] std::size_t probe_online_cpu_count_(IO io, Block block) noexcept {
    Value const online = read_value(PathBuilder{io, block, "/sys/devices/system/cpu/online"});
    return cpus_of_list(online.text()).value_or(AffinityMask{}).popcount();
}

// The page size that the kernel gives the process in the auxiliary vector
// (AT_PAGESZ), as sysconf(_SC_PAGESIZE) gives it.  The auxiliary vector door
// reads the vector.
[[nodiscard]] std::size_t probe_page_size_() noexcept {
    return os_door::read_auxiliary(os_door::AuxiliaryEntry::page_size).value_or(kFallbackPageSize);
}

// The kernel writes all three settings and brackets the active one, as in
// "always [madvise] never".  Either "always" or "madvise" counts as
// available, the second one when the allocation asks for it.
[[nodiscard]] bool probe_hugepage_2mb_available_(PathBuilder const& root) noexcept {
    Value const contents = read_value(PathBuilder{root}.add("/kernel/mm/transparent_hugepage/enabled"));
    base_core::TextView const text = text_of(contents.text());
    return base_core::find(text, "[always]").is_some() || base_core::find(text, "[madvise]").is_some();
}

// The text of a line of /proc/cpuinfo after its colon and the space after
// it, when the line starts with key.  No text when the line is another line.
[[nodiscard]] std::string_view field_of(std::string_view line, std::string_view key) noexcept {
    if (!line.starts_with(key)) return {};
    std::size_t const colon = base_core::find(text_of(line), ':').value_or(line.size());
    if (colon + 2 >= line.size()) return {};
    return tail_of(line, colon + 2);
}

// The vendor and the model of the CPU.  A text longer than the capacity of
// the topology reads as no text.
struct CpuNames {
    base_core::FixedText<Topology::cpu_text_capacity> vendor{};
    base_core::FixedText<Topology::cpu_text_capacity> model{};
};

// Writes field into name when name is empty and the field fits.
void keep_field(base_core::FixedText<Topology::cpu_text_capacity>& name, std::string_view field) noexcept {
    if (name.size() != 0 || field.empty()) return;
    base_core::FixedText<Topology::cpu_text_capacity> taken{};
    if (taken.append(text_of(field)).is_ok()) name = taken;
}

// Only the first entry is read.  This assumes that each CPU of the machine
// is the same model.  A line that the buffer cuts is not read, so a cut
// model name never reads as the model.
[[nodiscard]] CpuNames probe_cpu_vendor_and_model_(IO io, Block block) noexcept {
    CpuNames names{};
    base_core::FixedText<kCpuInfoCapacity> info{};
    if (os_door::read_file(io, block, "/proc/cpuinfo", info).is_err()) return names;
    std::string_view text = view_of(info.view());
    if (info.size() == kCpuInfoCapacity) {
        std::size_t const last_break = text.rfind('\n');
        text =
            last_break == std::string_view::npos ? std::string_view{} : std::string_view{text.data(), last_break + 1};
    }
    while (!text.empty() && (names.vendor.size() == 0 || names.model.size() == 0)) {
        std::size_t const line_end = base_core::find(text_of(text), '\n').value_or(text.size());
        std::string_view const line{text.data(), line_end};
        text = line_end == text.size() ? std::string_view{} : tail_of(text, line_end + 1);
        keep_field(names.vendor, field_of(line, "vendor_id"));
        keep_field(names.model, field_of(line, "model name"));
    }
    return names;
}

// The cache sizes and the line size that the probe found.  The probe sets
// each field to the value that the topology already holds, so a field that
// sysfs does not give keeps the fallback.
struct CacheGeometry {
    std::size_t l1d = 0;
    std::size_t l1i = 0;
    std::size_t l2 = 0;
    std::size_t l3 = 0;
    std::size_t line = 0;
};

// Each of the four steps of the probe below is a function of its own.
// noinline prevents an inline expansion of the four steps into probe_linux_.
// One function with all four steps has more than 60 KB of machine code in a
// Debug build, and the debug-information passes become slow on it.

// Reads the cache directory of one CPU into geometry.  A CPU with no cache
// directory keeps the fallback sizes.  An entry of the directory is an index
// directory when its name is "index" and at least one more character.
[[gnu::noinline]] void probe_cache_geometry_(PathBuilder const& root, CpuIndex cpu, CacheGeometry& geometry) noexcept {
    PathBuilder const cache_dir = PathBuilder{root}.add("/devices/system/cpu/cpu").add_number(cpu.raw()).add("/cache");
    if (!cache_dir.is_whole()) return;
    auto visit_index = [&](base_core::CText name) noexcept {
        std::string_view const entry = view_of(name.view());
        if (entry.size() < 6 || !entry.starts_with("index")) return os_door::Visit::proceed;
        PathBuilder index_dir = cache_dir;
        index_dir.add("/").add(name);
        Value const level_text = read_value(PathBuilder{index_dir}.add("/level"));
        Value const type_text = read_value(PathBuilder{index_dir}.add("/type"));
        Value const size_text = read_value(PathBuilder{index_dir}.add("/size"));
        Value const line_text = read_value(PathBuilder{index_dir}.add("/coherency_line_size"));

        ParsedInt const level = parse_leading_int(level_text.text());
        std::size_t const size = size_of_suffixed(size_text.text());
        ParsedSize const line = parse_leading_size(line_text.text());

        if (line.is_number && line.value > 0) geometry.line = line.value;
        if (size == 0) return os_door::Visit::proceed;

        int const level_value = level.is_number ? level.value : 0;
        std::string_view const type = type_text.text();
        if (level_value == 1) {
            // Sysfs reports the two halves of L1 as separate entries.  Some
            // designs report one unified cache instead, which stands for
            // both.
            if (type == "Data") {
                geometry.l1d = size;
            } else if (type == "Instruction") {
                geometry.l1i = size;
            } else if (type == "Unified") {
                geometry.l1d = size;
                geometry.l1i = size;
            }
        } else if (level_value == 2) {
            geometry.l2 = size;
        } else if (level_value == 3) {
            geometry.l3 = size;
        }
        return os_door::Visit::proceed;
    };
    static_cast<void>(
        os_door::for_each_entry(cache_dir.io(), cache_dir.block(), cache_dir.path().c_text(), visit_index));
}

// The packages that the probe fills, in ascending order of id (the packages).
// The first count slots hold the packages.  The root is the root of the
// sysfs tree of the probe.
struct PackageTable {
    Topology::Package (&slots)[Topology::package_capacity];
    PathBuilder const& root;
    std::size_t count = 0;
    bool is_refused = false;
};

// The id of the package of a CPU (the packages).
[[nodiscard]] std::size_t package_of_cpu_(PackageTable const& table, CpuIndex cpu) noexcept {
    Value const package_text = read_value(PathBuilder{table.root}
                                              .add("/devices/system/cpu/cpu")
                                              .add_number(cpu.raw())
                                              .add("/topology/physical_package_id"));
    ParsedInt const package = parse_leading_int(package_text.text());
    return package.is_number && package.value > 0 ? static_cast<std::size_t>(package.value) : 0;
}

// The position of the package with the id in the table, or the count of the
// table when the table holds no such package.  Complexity: linear in the
// packages.
[[nodiscard]] std::size_t package_position_(PackageTable const& table, std::size_t id) noexcept {
    std::size_t position = 0;
    while (position < table.count && table.slots[position].id != id) {
        ++position;
    }
    return position;
}

// Hardware threads on one core report the same core id, so the number of
// distinct ids is the number of physical cores, within one package.
// `core_id` is unique per package, not per machine: every socket numbers its
// cores from 0, so socket 1's core 0 and socket 0's core 0 collide.  Counting
// bare core_ids therefore reports the cores of a single socket and divides
// the true count by the number of sockets.
//
// Measured on the bench host (2 x EPYC 9655): 96 distinct core_ids against
// 192 distinct (package, core) pairs.  That undercount fed `smt_factor()`,
// which is `threads_ / cores_`, and turned an SMT2 machine into an apparent
// SMT4 one, a number plausible enough to pass the structural test in
// test_topology.cpp, which is why it went unnoticed.
//
// The pairs go into one sorted vector of keys, one key for each CPU, and the
// count of distinct keys is the count of the cores.  The keys of one package
// are adjacent, so the same walk gives each package its threads and its
// cores (the packages).  Zero when no CPU gives a core id.  Complexity: n
// log n in the CPUs.
[[nodiscard, gnu::noinline]] std::size_t count_cores_and_packages_(PathBuilder const& root, AffinityMask const& cpus,
                                                                   PackageTable& table) noexcept {
    std::vector<std::uint64_t> keys;
    for (CpuIndex const cpu : cpus) {
        Value const core_text =
            read_value(PathBuilder{root}.add("/devices/system/cpu/cpu").add_number(cpu.raw()).add("/topology/core_id"));
        ParsedInt const core = parse_leading_int(core_text.text());
        if (!core.is_number || core.value < 0) {
            table.is_refused = true;
            continue;
        }
        // A single-socket kernel, or one without package topology, ships no
        // physical_package_id.  Package 0 for all is then correct, and it
        // reduces this count to the count of one package.
        std::uint64_t const package_id = package_of_cpu_(table, cpu);
        keys.push_back((package_id << 32) | static_cast<std::uint32_t>(core.value));
    }
    std::sort(keys.begin(), keys.end());
    std::size_t cores = 0;
    std::uint64_t previous = ~std::uint64_t{0};
    for (std::size_t index = 0; index < keys.size(); ++index) {
        std::uint64_t const key = keys[index];
        bool const is_new_core = key != previous;
        previous = key;
        if (is_new_core) ++cores;
        std::size_t const package_id = key >> 32;
        bool const is_new_package = table.count == 0 || table.slots[table.count - 1].id != package_id;
        if (is_new_package && table.count == Topology::package_capacity) table.is_refused = true;
        if (table.is_refused) continue;
        if (is_new_package) {
            table.slots[table.count] = Topology::Package{.id = package_id};
            ++table.count;
        }
        Topology::Package& package = table.slots[table.count - 1];
        ++package.threads;
        if (is_new_core) ++package.cores;
    }
    return cores;
}

// Counts the L3 group of one CPU for the package of the group (the packages).
// The first CPU of the group gives the package, and the CPU must name the
// same package.  A new group counts one time.
void place_l3_group_(CpuIndex cpu, CpuIndex first_cpu, bool is_new, PackageTable& table) noexcept {
    if (table.is_refused) return;
    std::size_t const package_id = package_of_cpu_(table, first_cpu);
    std::size_t const position = package_position_(table, package_id);
    if (position == table.count || package_of_cpu_(table, cpu) != package_id) {
        table.is_refused = true;
        return;
    }
    if (is_new) ++table.slots[position].l3_groups;
}

// The L3 groups of the probe: the first count slots of the storage.
struct L3Groups {
    base_core::HeapArray<AffinityMask> slots{};
    std::size_t count = 0;
};

// True when the first count groups hold group.  Complexity: linear in the
// groups.
[[nodiscard]] bool holds_group(L3Groups const& groups, AffinityMask const& group) noexcept {
    std::size_t position = 0;
    for (AffinityMask const& held : groups.slots.view()) {
        if (position == groups.count) return false;
        if (held == group) return true;
        ++position;
    }
    return false;
}

// Every CPU that shares one L3 reports the same set in shared_cpu_list, so
// the set of each CPU, with each repeat dropped, leaves one entry for each
// L3.  The groups keep the order in which a CPU first reports them, and the
// storage holds one slot for each CPU, the most groups that the CPUs give.
//
// No group when no CPU gives an L3.  Each CPU also places its group in a
// package (the packages).  Complexity: linear in the CPUs times the groups.
[[nodiscard, gnu::noinline]] L3Groups probe_l3_groups_(Alloc alloc, PathBuilder const& root, AffinityMask const& cpus,
                                                       PackageTable& table) noexcept {
    L3Groups groups{.slots =
                        base_core::mint_heap_array(alloc, base_core::ElementCount{cpus.popcount()}, AffinityMask{})};
    for (CpuIndex const cpu : cpus) {
        PathBuilder const cache_dir =
            PathBuilder{root}.add("/devices/system/cpu/cpu").add_number(cpu.raw()).add("/cache");
        if (!cache_dir.is_whole()) continue;
        // The listing keeps the CPU list of the first L3 of the CPU, and the
        // group comes from that list after the listing.  A visitor of the
        // listing stores no borrow outside it (for_each_entry).
        Value shared_text{};
        bool is_l3_found = false;
        auto visit_index = [&cache_dir, &shared_text, &is_l3_found](base_core::CText name) noexcept {
            std::string_view const entry = view_of(name.view());
            if (entry.size() < 6 || !entry.starts_with("index")) return os_door::Visit::proceed;
            PathBuilder index_dir = cache_dir;
            index_dir.add("/").add(name);
            Value const level_text = read_value(PathBuilder{index_dir}.add("/level"));
            ParsedInt const level = parse_leading_int(level_text.text());
            if (!level.is_number || level.value != 3) return os_door::Visit::proceed;

            shared_text = read_value(PathBuilder{index_dir}.add("/shared_cpu_list"));
            is_l3_found = true;
            return os_door::Visit::stop;  // one L3 for each CPU
        };
        static_cast<void>(
            os_door::for_each_entry(cache_dir.io(), cache_dir.block(), cache_dir.path().c_text(), visit_index));
        if (!is_l3_found) continue;
        AffinityMask const group = cpus_of_list(shared_text.text()).value_or(AffinityMask{});
        if (group == AffinityMask{}) continue;
        bool const is_new = !holds_group(groups, group);
        place_l3_group_(cpu, *group.begin(), is_new, table);
        if (is_new && groups.count < groups.slots.size()) {
            groups.slots.set(groups.count, group);
            ++groups.count;
        }
    }
    return groups;
}

// The three parallel tables of the NUMA nodes: the ids, the CPUs and the
// distance rows.  No node when the tree names none.
struct NumaTables {
    base_core::HeapArray<NumaNodeId> node_ids{};
    base_core::HeapArray<AffinityMask> cores_on_node{};
    base_core::HeapArray<NumaDistance> distance{};
};

// The node ids in ascending order.  They are ids, not positions: a host with
// node0 and node2 gives {0, 2}.  The probe lists the node numbers first, so a
// number past the capacity of a NumaNodeId refuses the tree before this
// read.  Each node also counts for its packages (the packages).  Complexity:
// linear in the nodes times their CPUs, and quadratic in the nodes for the
// distances.
[[nodiscard, gnu::noinline]] NumaTables probe_numa_tables_(Alloc alloc, PathBuilder const& root,
                                                           NodeNumbers const& nodes, PackageTable& table) noexcept {
    NumaTables tables{};
    std::size_t const count = nodes.size();
    if (count == 0) return tables;

    tables.node_ids = base_core::mint_heap_array(alloc, base_core::ElementCount{count}, NumaNodeId::None);
    tables.cores_on_node = base_core::mint_heap_array(alloc, base_core::ElementCount{count}, AffinityMask{});
    tables.distance = base_core::mint_heap_array(alloc, base_core::ElementCount{count * count}, kRemoteDistance);

    std::size_t position = 0;
    for (std::uint8_t const node : nodes.view()) {
        PathBuilder const node_dir = PathBuilder{root}.add("/devices/system/node/node").add_number(node);
        tables.node_ids.set(position, NumaNodeId{node});
        Value const cpulist_text = read_value(PathBuilder{node_dir}.add("/cpulist"));
        AffinityMask const cpus_on_node = cpus_of_list(cpulist_text.text()).value_or(AffinityMask{});
        tables.cores_on_node.set(position, cpus_on_node);
        // The node counts one time for each package that one of its CPUs
        // names (the packages).  A CPU of no package of the table refuses the
        // table.  Complexity: linear in the CPUs of the node times the
        // packages.
        bool is_counted[Topology::package_capacity]{};
        for (CpuIndex const cpu : cpus_on_node) {
            if (table.is_refused) break;
            std::size_t const package = package_position_(table, package_of_cpu_(table, cpu));
            if (package == table.count) {
                table.is_refused = true;
            } else if (!is_counted[package]) {
                is_counted[package] = true;
                ++table.slots[package].numa_nodes;
            }
        }

        // A row with one entry per node indexes by position.  A missing row,
        // or one of another length, reads as the conventional distances: 10
        // to the node itself and 20 to each other node, which the storage
        // already holds apart from the node itself.
        Value const distance_text = read_value(PathBuilder{node_dir}.add("/distance"));
        NumaDistanceRow const row = distance_row_of(distance_text.text()).value_or(NumaDistanceRow{});
        if (row.size() == count) {
            std::size_t column = 0;
            for (NumaDistance const distance : row.view()) {
                tables.distance.set(position * count + column, distance);
                ++column;
            }
        } else {
            tables.distance.set(position * count + position, kLocalDistance);
        }
        ++position;
    }
    return tables;
}

}  // namespace

}  // namespace topology_detail

Topology::Topology(::foundation::effects::cap::Alloc alloc, ::foundation::effects::cap::IO io,
                   ::foundation::effects::cap::Block block, TextView sysfs_root) noexcept {
    // The online CPUs of the host, then the CPUs of the process, then one
    // CPU, as the count of the standard library falls back.
    std::size_t const online = topology_detail::probe_online_cpu_count_(io, block);
    std::size_t const allowed = topology_detail::process_cpu_count_at_load;
    cores_ = online != 0 ? online : allowed != 0 ? allowed : 1;
    threads_ = cores_;

    process_cpus_ = (allowed > 0) ? allowed : threads_;

    page_size_ = topology_detail::probe_page_size_();

    topology_detail::PathBuilder const root{io, block, sysfs_root};
    hugepage_2mb_ = topology_detail::probe_hugepage_2mb_available_(root);

    topology_detail::CpuNames const names = topology_detail::probe_cpu_vendor_and_model_(io, block);
    cpu_vendor_ = names.vendor;
    cpu_model_ = names.model;

    // One node with id 0, the conventional distance from a node to itself,
    // and the first CPUs of the host, as many as a mask holds.
    std::size_t const last_cpu = ::foundation::core::min(cores_, AffinityMask::kBits) - 1;
    numa_node_ids_ = mint_heap_array(alloc, ElementCount{1}, NumaNodeId{0});
    cores_on_node_ =
        mint_heap_array(alloc, ElementCount{1},
                        AffinityMask::range(0, ::foundation::core::narrow<std::uint16_t>(last_cpu).value_or(0)));
    numa_distance_ = mint_heap_array(alloc, ElementCount{1}, topology_detail::kLocalDistance);

    probe_linux_(alloc, io, block, sysfs_root);
}

// The members free their storage after this empty body.
Topology::~Topology() noexcept {}

namespace {

// The size characters at first of a probed text of the topology, or "?"
// when the probe read none.
[[nodiscard]] TextView probed_text(TextView text) noexcept {
    if (text.size() == 0) return TextView{"?"};
    return text;
}

// The name of a source of the facts of a topology, for the summary.
[[nodiscard]] TextView source_name(Topology::Source source) noexcept {
    if (source == Topology::Source::Sysfs) return TextView{"Sysfs"};
    if (source == Topology::Source::CpuPastCapacity) return TextView{"CpuPastCapacity"};
    if (source == Topology::Source::NodePastCapacity) return TextView{"NodePastCapacity"};
    return TextView{"Fallback"};
}

}  // namespace

Result<TextView, Full<char>> Topology::format_summary(FixedText<summary_capacity>& out) const noexcept {
    return format(out,
                  "fixy::Topology(source={}):\n"
                  "  CPU:    vendor=\"{}\" model=\"{}\"\n"
                  "  Cores:  physical={} smt_threads={} smt_factor={} process_allowed={}\n"
                  "  Caches: l1d={} KB l1i={} KB l2={} KB l3={} MB line={}\n"
                  "  Groups: l3_clusters={} largest_l3_group_cpus={}\n"
                  "  NUMA:   nodes={}\n"
                  "  Memory: page_size={} B hugepage_2mb={}\n",
                  source_name(source_), probed_text(cpu_vendor_.view()), probed_text(cpu_model_.view()), cores_,
                  threads_, smt_factor(), process_cpus_, l1d_ / 1024, l1i_ / 1024, l2_ / 1024, l3_ / (1024 * 1024),
                  line_, l3_group_count_, largest_l3_group_cpus(), numa_nodes(), page_size_,
                  hugepage_2mb_ ? TextView{"yes"} : TextView{"no"});
}

std::size_t Topology::largest_l3_group_cpus() const noexcept {
    std::size_t largest = 0;
    for (AffinityMask const& group : l3_groups()) {
        largest = ::foundation::core::max(largest, std::size_t{group.popcount()});
    }
    return largest == 0 ? threads_ : largest;
}

Option<std::size_t> Topology::numa_position_(NumaNodeId node) const noexcept {
    std::size_t position = 0;
    for (NumaNodeId const held : numa_node_ids_.view()) {
        if (held == node) return Option<std::size_t>::some(position);
        ++position;
    }
    return none;
}

Option<NumaDistance> Topology::numa_distance(NumaNodeId from, NumaNodeId to) const noexcept {
    std::size_t const count = numa_node_ids_.size();
    for (std::size_t const from_position : numa_position_(from)) {
        for (std::size_t const to_position : numa_position_(to)) {
            return Option<NumaDistance>::some(*numa_distance_.view()
                                                   .get(from_position * count + to_position)
                                                   .expect("the distances hold a row of each node for each node"));
        }
    }
    return none;
}

AffinityMask Topology::cores_on_node(NumaNodeId node) const noexcept {
    for (std::size_t const position : numa_position_(node)) {
        return *cores_on_node_.view().get(position).expect("the CPUs hold an entry for each node");
    }
    return AffinityMask{};
}

Option<NumaNodeId> Topology::numa_node_of_cpu(CpuIndex cpu) const noexcept {
    std::size_t position = 0;
    for (AffinityMask const& cpus : cores_on_node_.view()) {
        if (cpus.holds(cpu)) {
            return Option<NumaNodeId>::some(
                *numa_node_ids_.view().get(position).expect("the node ids hold an entry for each node"));
        }
        ++position;
    }
    return none;
}

void Topology::log_summary() const noexcept {
    // A truncated summary keeps its first characters in the text, and the
    // report writes them.
    FixedText<summary_capacity> text{};
    static_cast<void>(format_summary(text));
    report(Sink::Err, "{}", text.view());
}

void Topology::probe_linux_(::foundation::effects::cap::Alloc alloc, ::foundation::effects::cap::IO io,
                            ::foundation::effects::cap::Block block, TextView sysfs_root) noexcept {
    using namespace topology_detail;

    PathBuilder const root{io, block, sysfs_root};
    base_core::Option<AffinityMask> enumerated = enumerate_cpus_(root);
    if (enumerated.is_none()) {
        // A CPU past the capacity of a mask refuses the tree, and the
        // topology keeps the fallback values and no CPU.
        source_ = Source::CpuPastCapacity;
        return;
    }
    AffinityMask const cpus = std::move(enumerated).value_or(AffinityMask{});
    if (cpus == AffinityMask{}) return;  // no sysfs: keep the fallback values

    // A node past the capacity of a NumaNodeId refuses the tree in the same
    // way, before the probe writes a fact.  A tree that lists no node gives
    // the topology one node.
    base_core::Result<NodeNumbers, NodeListingRefusal> listed_nodes =
        numbered_nodes(PathBuilder{root}.add("/devices/system/node"));
    bool const is_node_past_capacity = listed_nodes.is_err_and(
        [](NodeListingRefusal refusal) noexcept { return refusal == NodeListingRefusal::NodePastCapacity; });
    if (is_node_past_capacity) {
        source_ = Source::NodePastCapacity;
        return;
    }
    NodeNumbers const nodes = std::move(listed_nodes).value_or(NodeNumbers{});

    // Sysfs beats the count of the online CPUs when CPUs have been unplugged,
    // but only because `enumerate_cpus_` filters on `cpuN/online`.  The
    // directory glob on its own counts unplugged CPUs.
    threads_ = cpus.popcount();

    // Reading one CPU's caches assumes every core has the same hierarchy.  A
    // part that mixes performance and efficiency cores would need each core
    // probed separately.

    // A CPU with no cache directory keeps the fallback sizes, and the probe
    // goes on to the cores, the L3 groups and the NUMA nodes.
    CacheGeometry geometry{.l1d = l1d_, .l1i = l1i_, .l2 = l2_, .l3 = l3_, .line = line_};
    probe_cache_geometry_(root, *cpus.begin(), geometry);
    l1d_ = geometry.l1d;
    l1i_ = geometry.l1i;
    l2_ = geometry.l2;
    l3_ = geometry.l3;
    line_ = geometry.line;

    PackageTable table{.slots = packages_, .root = root};
    const std::size_t physical_cores = count_cores_and_packages_(root, cpus, table);
    if (physical_cores != 0) {
        cores_ = physical_cores;
    }

    L3Groups groups = probe_l3_groups_(alloc, root, cpus, table);
    if (groups.count != 0) {
        l3_groups_ = std::move(groups.slots);
        l3_group_count_ = groups.count;
    }

    NumaTables numa = probe_numa_tables_(alloc, root, nodes, table);
    if (numa.node_ids.size() != 0) {
        numa_node_ids_ = std::move(numa.node_ids);
        cores_on_node_ = std::move(numa.cores_on_node);
        numa_distance_ = std::move(numa.distance);
    } else {
        // The tree names no node, and the topology then holds one node.
        for (std::size_t position = 0; position < table.count; ++position) {
            table.slots[position].numa_nodes = 1;
        }
    }
    package_count_ = table.is_refused ? 0 : table.count;

    source_ = Source::Sysfs;
}

}  // namespace fixy::topology
