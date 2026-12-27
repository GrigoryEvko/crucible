#include <fixy/os/Topology.h>

#include <fixy/atoms/Syscall.h>
#include <fixy/os/GrantKey.h>
#include <foundation/NoObject.h>
#include <foundation/StartOrder.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Region.h>
#include <foundation/core/Sort.h>
#include <foundation/core/Text.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
#include <foundation/os/PathText.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <cstdint>
#include <utility>

// The probe of the topology.  It runs one time for each process, so this file
// is the one place that compiles it, and an includer of Topology.h compiles
// none of the reads.
//
// Reads
//   The probe reads each file of sysfs and of /proc through the file door
//   foundation::os::read_file, and it lists each directory through the
//   sorted listing foundation::os::list_entries, so no fact depends on the
//   order of the file system.  The doors take the tags IO and Block of the
//   context of the load, and the listing takes its tag Alloc too.  Each path
//   of the probe holds the three tags, so each read gives them.  It reads the
//   affinity of the process with the raw system call primitive.  Each read
//   gives a Result,
//   and an error keeps the fallback of the fact that the read gives.  The
//   probe reads each file one time: the table of the packages keeps the id
//   of each CPU after its read (package_of_cpu_), the table of the caches
//   keeps each cache, and a CPU of a cache or a die already read reads no
//   list of it again.  No
//   read throws, so the probe has no handler of an exception.  The groups and the
//   nodes live in HeapArrays of the allocation door, with the tag Alloc of the
//   context, and a failed allocation ends the process, as each failed
//   allocation of the tree does.
//
// CPUs and nodes
//   A set of CPUs is an AffinityMask, so the probe reads a CPU id from 0 to
//   AffinityMask::kMaxCore.  A CPU directory past it, and each list of the
//   tree that names a CPU past it (an L3 cache, a node, the SMT siblings, the
//   isolated and the nohz_full CPUs), refuses the tree with the source
//   CpuPastCapacity.  A node id is a NumaNodeId, from 0 to 253, and a
//   node directory past it refuses the tree with the source
//   NodePastCapacity.  The probe reads each list before it writes a fact, so
//   a refused tree keeps the fallback values, and no fact of it is cut.
//
// Map of the CPUs
//   The probe keeps the facts of each CPU that was online at the probe: its
//   core, L3 group and package slots, its node and its isolation.  The map is
//   a snapshot: a CPU that goes offline or online after the probe is not in
//   it.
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
//   at the start step process_cpu_count of foundation/StartOrder.h, after the
//   start-up check of the kernel floor.  A child of fork keeps the count of
//   its parent, as it keeps each other fact of a topology that the parent
//   probed.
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
//
// Dies, clusters and traits
//   The kernel reads the die of each CPU from the extended topology of the
//   CPU and writes it in topology/die_cpus_list, so the probe reads that list
//   and no CPUID leaf: a probe of a tree under another root never reads the
//   host.  A tree with no die list gives each L3 group as a die.  A cluster is
//   the list topology/cluster_cpus_list of a CPU whose cluster_id names one.
//   The type of a core comes from the CPU lists of the core PMUs of a hybrid
//   part (devices/cpu_core and devices/cpu_atom), the capacity from
//   cpu_capacity, and the preferred rank from the ranking of the AMD driver,
//   else from the highest performance of ACPI CPPC.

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

[[nodiscard]] Digits read_digits(base_core::TextView text, std::size_t position) noexcept {
    Digits digits{.end = position};
    for (char const character : text.suffix_after(position)) {
        if (character < '0' || character > '9') break;
        auto const digit = static_cast<std::uint64_t>(character - '0');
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

[[nodiscard]] ParsedInt parse_leading_int(base_core::TextView text) noexcept {
    bool const is_negative = base_core::starts_with(text, "-");
    std::size_t const first_digit = is_negative ? 1 : 0;
    Digits const digits = read_digits(text, first_digit);
    if (digits.end == first_digit || digits.is_too_large) return ParsedInt{};
    constexpr auto kLargest = static_cast<std::uint64_t>(__INT_MAX__);
    if (digits.magnitude > (is_negative ? kLargest + 1 : kLargest)) return ParsedInt{};
    std::int64_t const signed_value =
        is_negative ? -static_cast<std::int64_t>(digits.magnitude) : static_cast<std::int64_t>(digits.magnitude);
    return ParsedInt{.is_number = true, .value = static_cast<int>(signed_value), .used = digits.end};
}

[[nodiscard]] ParsedSize parse_leading_size(base_core::TextView text) noexcept {
    Digits const digits = read_digits(text, 0);
    if (digits.end == 0 || digits.is_too_large) return ParsedSize{};
    return ParsedSize{.is_number = true, .value = static_cast<std::size_t>(digits.magnitude)};
}

// The last character of text, or the zero character for an empty text.
[[nodiscard]] char last_character_of(base_core::TextView text) noexcept {
    char last = '\0';
    if (text.size() == 0) return last;
    for (char const character : text.suffix_after(text.size() - 1)) {
        last = character;
    }
    return last;
}

// The count of the blanks, ' ' and '\t', at the start of text.  Complexity:
// linear in the blanks.
[[nodiscard]] std::size_t count_leading_blanks(base_core::TextView text) noexcept {
    std::size_t count = 0;
    for (char const character : text) {
        if (character != ' ' && character != '\t') break;
        ++count;
    }
    return count;
}

// The count of the characters of text up to its last line break and with it,
// or zero for a text with no line break.  Complexity: linear in the
// characters.
[[nodiscard]] std::size_t count_through_last_break(base_core::TextView text) noexcept {
    std::size_t through = 0;
    std::size_t position = 0;
    for (char const character : text) {
        ++position;
        if (character == '\n') through = position;
    }
    return through;
}

// The core of a CPU id, or no value for an id that no AffinityMask holds.
[[nodiscard]] base_core::Option<std::uint16_t> core_of(int id) noexcept {
    if (id < 0 || id > AffinityMask::kMaxCore) return base_core::none;
    return base_core::narrow<std::uint16_t>(id);
}

[[nodiscard]] std::size_t size_of_suffixed(base_core::TextView text) noexcept {
    if (text.size() == 0) return 0;
    std::size_t multiplier = 1;
    base_core::TextView digits = text;
    char const suffix = static_cast<char>(last_character_of(text) | 0x20);  // the lowercase letter
    if (suffix == 'k' || suffix == 'm' || suffix == 'g') {
        multiplier = suffix == 'k' ? std::size_t{1} << 10 : suffix == 'm' ? std::size_t{1} << 20 : std::size_t{1} << 30;
        digits = text.prefix_up_to(text.size() - 1);
    }
    ParsedSize const parsed = parse_leading_size(digits);
    if (!parsed.is_number) return 0;
    std::size_t bytes = 0;
    if (__builtin_mul_overflow(parsed.value, multiplier, &bytes)) return ~std::size_t{0};
    return bytes;
}

// The set of a CPU list of sysfs, through the one parser of
// fixy/os/CpuList.h: the empty set for a malformed list, and the refusal
// CpuPastCapacity for a CPU past the last core of a mask.  Complexity: linear
// in the characters and in the cores of each range.
[[nodiscard]] CpuListRead cpus_of_list(base_core::TextView text) noexcept { return parse_cpu_list(text); }

// The refusal that the lists of one probe collect: a list of the tree that
// names a CPU past the capacity of a mask refuses the whole tree, so the
// topology never holds a cut set.
struct ListRefusal {
    bool is_cpu_past_capacity = false;
};

// The set of a list of sysfs, or the empty set for a malformed list.  A CPU
// past the capacity of a mask gives the empty set and marks the refusal.
[[nodiscard]] AffinityMask cpus_or_refusal(base_core::TextView text, ListRefusal& refusal) noexcept {
    return parse_cpu_list(text).match([](AffinityMask cpus) noexcept { return cpus; },
                                      [&refusal](CpuPastCapacity) noexcept {
                                          refusal.is_cpu_past_capacity = true;
                                          return AffinityMask{};
                                      });
}

// The distance row of a text, or no value for a malformed text, a number
// past one byte, and more numbers than a row holds.
[[nodiscard]] base_core::Option<NumaDistanceRow> distance_row_of(base_core::TextView text) noexcept {
    NumaDistanceRow row{};
    base_core::TextView rest = text;
    while (rest.size() != 0) {
        rest = rest.suffix_after(count_leading_blanks(rest));
        if (rest.size() == 0) break;
        ParsedInt const parsed = parse_leading_int(rest);
        if (!parsed.is_number) return base_core::none;
        rest = rest.suffix_after(parsed.used);
        base_core::Option<std::uint8_t> distance = base_core::narrow<std::uint8_t>(parsed.value);
        if (distance.is_none()) return base_core::none;
        if (row.append(NumaDistance{std::move(distance).value_or(0)}).is_err()) return base_core::none;
    }
    return base_core::Option<NumaDistanceRow>::some(row);
}

}  // namespace

std::size_t parse_size_suffix_(TextView text) noexcept { return size_of_suffixed(text); }

Option<NumaDistanceRow> parse_distance_row_(TextView text) noexcept { return distance_row_of(text); }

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

// The count of the CPU ids of a mask, the size of each table of the map that
// a CPU id indexes.
using ::foundation::algebra::lattices::cpu_capacity;

// The tags of the context of the load, which each read of the probe gives to
// the file door and the directory door, and the tag of the storage.
using IO = ::foundation::effects::cap::IO;
using Block = ::foundation::effects::cap::Block;
using Alloc = ::foundation::effects::cap::Alloc;

// The most entries of a directory that the probe lists.  A directory of
// sysfs that the probe lists holds at most an entry for each CPU id of a mask
// and some more entries, so a listing past the bound reads as a listing that
// failed.
inline constexpr os_door::EntryBound kListingBound = os_door::EntryBound::constant<cpu_capacity + 1024>();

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
    PathBuilder(Alloc alloc, IO io, Block block, base_core::TextView root) noexcept
        : alloc_{alloc}, io_{io}, block_{block} {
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
    [[nodiscard]] Alloc alloc() const noexcept { return alloc_; }
    [[nodiscard]] IO io() const noexcept { return io_; }
    [[nodiscard]] Block block() const noexcept { return block_; }

private:
    [[no_unique_address]] Alloc alloc_;
    [[no_unique_address]] IO io_;
    [[no_unique_address]] Block block_;
    Path path_{};
    bool is_whole_ = true;
};

// Gives each entry of the directory to visit in the byte order of the names
// (list_entries of foundation/os/Directory.h), so the facts of the probe do
// not depend on the order of the file system.  False when the listing fails
// or passes kListingBound.  Complexity: the listing and its sort, and one
// call of visit for each entry.
template <class Visitor>
[[nodiscard]] bool visit_sorted_entries(PathBuilder const& directory, Visitor& visit) noexcept {
    base_core::Result<os_door::EntryList, os_door::ListingError> const listed = os_door::list_entries(
        directory.alloc(), directory.io(), directory.block(), directory.path().c_text(), kListingBound);
    return listed.match(
        [&visit](os_door::EntryList const& list) noexcept {
            list.for_each(visit);
            return true;
        },
        [](os_door::ListingError) noexcept { return false; });
}

// The text of one value file of sysfs, as the probe read it before the
// doors: each line joined to the line before it with one space, as a loop
// of std::getline joins them, and the white space at the end removed.
// Empty when the read fails.
class Value {
public:
    [[nodiscard]] base_core::TextView text() const& noexcept { return bytes_.view().prefix_up_to(size_); }
    base_core::TextView text() const&& = delete("the text of a temporary Value points into an object that the full "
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
[[nodiscard]] base_core::Option<int> id_of_entry(base_core::CText name, base_core::TextView prefix) noexcept {
    base_core::TextView const text = name.view();
    if (text.size() <= prefix.size() || !base_core::starts_with(text, prefix)) return base_core::none;
    base_core::TextView const tail = text.suffix_after(prefix.size());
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
    auto visit_entry = [&ids, &is_past_the_mask](os_door::DirectoryEntry const& entry) noexcept {
        for (int const id : id_of_entry(entry.name().c_text(), "cpu")) {
            base_core::Option<std::uint16_t> const core = core_of(id);
            is_past_the_mask = core.is_none();
            for (std::uint16_t const in_mask : core) {
                ids = AffinityLattice::join(ids, AffinityMask::single(in_mask));
            }
        }
        return is_past_the_mask ? os_door::Visit::stop : os_door::Visit::proceed;
    };
    bool const is_listed = visit_sorted_entries(directory, visit_entry);
    if (is_past_the_mask) return base_core::err(CpuListingRefusal::CpuPastCapacity);
    if (!is_listed) return base_core::err(CpuListingRefusal::Unlisted);
    return ids;
}

// The numbers of the NUMA nodes of a node directory, in ascending order.
using NodeNumbers = base_core::FixedList<std::uint8_t, kMaxNumaNodes>;

// Why the entries of a node directory give no list: the listing failed, or an
// entry names a node at or past kMaxNumaNodes, which no NumaNodeId holds.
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
    auto visit_entry = [&numbers, &is_past_capacity](os_door::DirectoryEntry const& entry) noexcept {
        for (int const id : id_of_entry(entry.name().c_text(), "node")) {
            base_core::Option<std::uint8_t> number = base_core::narrow<std::uint8_t>(id);
            is_past_capacity = number.is_none() || id >= int{kMaxNumaNodes};
            if (is_past_capacity) break;
            std::uint8_t const node = std::move(number).value_or(0);
            std::size_t position = 0;
            for (std::uint8_t const held : numbers.view()) {
                if (held >= node) break;
                ++position;
            }
            // Each number is below kMaxNumaNodes and the list holds each
            // number one time, so the list has room and the position fits.
            bool const is_inserted = base_core::Index<kMaxNumaNodes>::check(position).match(
                [&numbers, node](base_core::Index<kMaxNumaNodes> at) noexcept {
                    return numbers.insert(at, node).is_ok();
                },
                [] noexcept { return false; });
            CRUCIBLE_FATAL_INVARIANT(is_inserted);
        }
        return is_past_capacity ? os_door::Visit::stop : os_door::Visit::proceed;
    };
    bool const is_listed = visit_sorted_entries(directory, visit_entry);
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
        if (online.text() == base_core::TextView{"0"}) continue;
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

// The read of the CPUs of the process, at the start step process_cpu_count
// of foundation/StartOrder.h: after the start-up check of the kernel floor,
// so the raw calls run on a kernel that the check admitted, and before each
// constructor with no priority.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::process_cpu_count))]] void
record_process_cpu_count() noexcept {
    process_cpu_count_at_load = probe_process_cpu_count_();
}

// The count of the online CPUs of the host, from the list of the kernel, as
// get_nprocs(3) of the C library reads it.  It reads /sys of the host and not
// the tree of a test, as the count of the standard library that the probe
// read before.  Zero when the list cannot be read, or when it names a CPU
// past the last core of a mask.
[[nodiscard]] std::size_t probe_online_cpu_count_(Alloc alloc, IO io, Block block) noexcept {
    Value const online = read_value(PathBuilder{alloc, io, block, "/sys/devices/system/cpu/online"});
    return cpus_of_list(online.text()).value_or(AffinityMask{}).popcount();
}

// The page size that the kernel gives the process in the auxiliary vector
// (AT_PAGESZ), as sysconf(_SC_PAGESIZE) gives it.  The auxiliary vector door
// reads the vector.
[[nodiscard]] std::size_t probe_page_size_() noexcept {
    return os_door::read_auxiliary(os_door::AuxiliaryEntry::page_size).value_or(kFallbackPageSize);
}

// The text of a line of /proc/cpuinfo after its colon and the space after
// it, when the line starts with key.  No text when the line is another line.
[[nodiscard]] base_core::TextView field_of(base_core::TextView line, base_core::TextView key) noexcept {
    if (!base_core::starts_with(line, key)) return {};
    std::size_t const colon = base_core::find(line, ':').value_or(line.size());
    if (colon + 2 >= line.size()) return {};
    return line.suffix_after(colon + 2);
}

// The vendor and the model of the CPU.  A text longer than the capacity of
// the topology reads as no text.
struct CpuNames {
    base_core::FixedText<Topology::cpu_text_capacity> vendor{};
    base_core::FixedText<Topology::cpu_text_capacity> model{};
};

// Writes field into name when name is empty and the field fits.
void keep_field(base_core::FixedText<Topology::cpu_text_capacity>& name, base_core::TextView field) noexcept {
    if (name.size() != 0 || field.size() == 0) return;
    base_core::FixedText<Topology::cpu_text_capacity> taken{};
    if (taken.append(field).is_ok()) name = taken;
}

// Only the first entry is read.  This assumes that each CPU of the machine
// is the same model.  A line that the buffer cuts is not read, so a cut
// model name never reads as the model.
[[nodiscard]] CpuNames probe_cpu_vendor_and_model_(IO io, Block block) noexcept {
    CpuNames names{};
    base_core::FixedText<kCpuInfoCapacity> info{};
    if (os_door::read_file(io, block, "/proc/cpuinfo", info).is_err()) return names;
    base_core::TextView text = info.view();
    if (info.size() == kCpuInfoCapacity) text = text.prefix_up_to(count_through_last_break(text));
    while (text.size() != 0 && (names.vendor.size() == 0 || names.model.size() == 0)) {
        std::size_t const line_end = base_core::find(text, '\n').value_or(text.size());
        base_core::TextView const line = text.prefix_up_to(line_end);
        text = text.suffix_after(line_end + 1);
        keep_field(names.vendor, field_of(line, "vendor_id"));
        keep_field(names.model, field_of(line, "model name"));
    }
    return names;
}

// Each step of the probe below is a function of its own.  noinline prevents
// an inline expansion of the steps into probe_linux_.  One function with all
// the steps has more than 60 KB of machine code in a Debug build, and the
// debug-information passes become slow on it.

// The kind of a cache from the type text of its index.  A tree with no type
// file gives a unified cache, and a type that names no cache gives no kind.
[[nodiscard]] base_core::Option<CacheKind> kind_of_type(base_core::TextView type) noexcept {
    if (type == base_core::TextView{"Data"}) return base_core::Option<CacheKind>::some(CacheKind::Data);
    if (type == base_core::TextView{"Instruction"}) return base_core::Option<CacheKind>::some(CacheKind::Instruction);
    if (type == base_core::TextView{"Unified"} || type.size() == 0) {
        return base_core::Option<CacheKind>::some(CacheKind::Unified);
    }
    return base_core::none;
}

// The most cache indexes of one CPU that the probe keeps: an L1 data and an L1
// instruction cache, an L2, an L3 and an L4 fit with room.
constexpr std::size_t kCacheIndexesPerCpu = 8;

// The caches that the probe read: the first count slots, in the order of the
// reads.
struct CacheScratch {
    base_core::HeapArray<CacheGroup> slots{};
    std::size_t count = 0;
};

// The cache of the level and the kind that holds the CPU among the caches, or
// no value.  A unified cache also answers for the data and the instruction
// kinds.  Complexity: linear in the caches.
[[nodiscard]] base_core::Option<CacheGroup> find_cache(base_core::View<CacheGroup const> caches, CpuIndex cpu,
                                                       CacheLevel level, CacheKind kind) noexcept {
    base_core::Option<CacheGroup> unified{};
    for (CacheGroup const& group : caches) {
        if (group.level != level || !group.cpus.holds(cpu)) continue;
        if (group.kind == kind) return base_core::Option<CacheGroup>::some(group);
        if (group.kind == CacheKind::Unified && unified.is_none()) unified = base_core::Option<CacheGroup>::some(group);
    }
    return unified;
}

// The caches of one CPU, read into the scratch: each index of a level and a
// kind that no cache of the scratch gives the CPU yet.  A CPU has one cache of
// each level and kind, so the first list that names the CPU wins, and the
// probe reads the size, the line and the list of a cache one time.  A cache
// holds the online CPUs of its list and the CPU itself.  An index with no list
// gives no cache.  An entry of the directory is an index directory when its
// name is "index" and at least one more character.
[[gnu::noinline]] void probe_caches_of_cpu_(PathBuilder const& root, AffinityMask const& cpus, CpuIndex cpu,
                                            CacheScratch& caches, ListRefusal& refusal) noexcept {
    PathBuilder const cache_dir = PathBuilder{root}.add("/devices/system/cpu/cpu").add_number(cpu.raw()).add("/cache");
    if (!cache_dir.is_whole()) return;
    AffinityMask const self = ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(AffinityMask{});
    auto visit_index = [&](os_door::DirectoryEntry const& listed) noexcept {
        base_core::TextView const entry = listed.name().view();
        if (entry.size() < 6 || !base_core::starts_with(entry, base_core::TextView{"index"})) {
            return os_door::Visit::proceed;
        }
        PathBuilder index_dir = cache_dir;
        index_dir.add("/").add(listed.name().c_text());
        Value const level_text = read_value(PathBuilder{index_dir}.add("/level"));
        Value const type_text = read_value(PathBuilder{index_dir}.add("/type"));
        ParsedInt const level = parse_leading_int(level_text.text());
        base_core::Option<CacheKind> const kind = kind_of_type(type_text.text());
        if (!level.is_number || level.value < 1 || level.value > 0xFFFF || kind.is_none()) {
            return os_door::Visit::proceed;
        }
        CacheLevel const at{base_core::wrapping_narrow<std::uint16_t>(level.value)};
        CacheKind const held = base_core::Option<CacheKind>{kind}.value_or(CacheKind::Unified);
        base_core::View<CacheGroup const> const read =
            caches.slots.view().window(0, caches.count).expect("the scratch holds count caches");
        bool const is_known = find_cache(read, cpu, at, held).is_some_and([held](CacheGroup const& group) noexcept {
            return group.kind == held;
        });
        if (is_known) return os_door::Visit::proceed;
        if (caches.count == caches.slots.size()) return os_door::Visit::stop;
        Value const shared_text = read_value(PathBuilder{index_dir}.add("/shared_cpu_list"));
        AffinityMask const shared = cpus_or_refusal(shared_text.text(), refusal);
        if (shared == AffinityMask{}) return os_door::Visit::proceed;
        Value const size_text = read_value(PathBuilder{index_dir}.add("/size"));
        Value const line_text = read_value(PathBuilder{index_dir}.add("/coherency_line_size"));
        ParsedSize const line = parse_leading_size(line_text.text());
        std::uint32_t const line_bytes =
            line.is_number ? base_core::narrow<std::uint32_t>(line.value).value_or(0) : std::uint32_t{0};
        caches.slots.set(caches.count, CacheGroup{
                                           .cpus = AffinityLattice::join(AffinityLattice::meet(shared, cpus), self),
                                           .size_bytes = size_of_suffixed(size_text.text()),
                                           .line_bytes = line_bytes,
                                           .level = at,
                                           .kind = held,
                                       });
        ++caches.count;
        return os_door::Visit::proceed;
    };
    static_cast<void>(visit_sorted_entries(cache_dir, visit_index));
}

// The caches of the online CPUs, in the order of the level, then of the kind,
// then of the first CPU (the caches).  The sort runs on a key of the three and
// the position of the read, so two caches of one key keep their order.
// Complexity: linear in the CPUs times their indexes for the reads, times the
// caches for each look-up, and n log n in the caches for the sort.
[[nodiscard, gnu::noinline]] base_core::HeapArray<CacheGroup>
probe_cache_table_(Alloc alloc, PathBuilder const& root, AffinityMask const& cpus, ListRefusal& refusal) noexcept {
    CacheScratch caches{
        .slots = base_core::mint_heap_array(
            alloc,
            base_core::HeapCount<CacheGroup>::expect_fits(
                cpus.popcount() * kCacheIndexesPerCpu, "the cache indexes of at most cpu_capacity CPUs fit a layout"),
            CacheGroup{})};
    for (CpuIndex const cpu : cpus) {
        probe_caches_of_cpu_(root, cpus, cpu, caches, refusal);
    }
    base_core::HeapArray<std::uint64_t> keys =
        base_core::mint_heap_array(alloc,
                                   base_core::HeapCount<std::uint64_t>::expect_fits(
                                       caches.count, "the caches of at most cpu_capacity CPUs fit a layout"),
                                   std::uint64_t{0});
    for (std::size_t position = 0; position < caches.count; ++position) {
        CacheGroup const& group = *caches.slots.view().get(position).expect("the scratch holds count caches");
        std::uint64_t const first = group.cpus.first().map([](CpuIndex cpu) noexcept { return cpu.raw(); }).value_or(0);
        keys.set(position, (std::uint64_t{group.level.raw()} << 48)
                               | (std::uint64_t{static_cast<std::uint16_t>(group.kind)} << 32) | (first << 16)
                               | position);
    }
    base_core::HeapArray<std::uint64_t> scratch =
        base_core::mint_heap_array(alloc, base_core::HeapCount<std::uint64_t>::of(keys), std::uint64_t{0});
    keys = base_core::with_mut(std::move(keys), [&scratch](auto elements) noexcept {
        scratch = base_core::with_mut(std::move(scratch), [&elements](auto room) noexcept {
            base_core::sort_stably(std::move(elements), std::move(room), base_core::Ascending{})
                .expect("a sort of the keys with a scratch of the same count");
        });
    });
    base_core::HeapArray<CacheGroup> table =
        base_core::mint_heap_array(alloc,
                                   base_core::HeapCount<CacheGroup>::expect_fits(
                                       caches.count, "the caches of at most cpu_capacity CPUs fit a layout"),
                                   CacheGroup{});
    std::size_t position = 0;
    for (std::uint64_t const key : keys.view()) {
        table.set(position, *caches.slots.view().get(key & 0xFFFF).expect("a key holds the position of its read"));
        ++position;
    }
    return table;
}

// The size of the cache of the level and the kind that holds the CPU, or the
// fallback when no cache gives a size.
[[nodiscard]] std::size_t size_at(base_core::View<CacheGroup const> caches, CpuIndex cpu, CacheLevel level,
                                  CacheKind kind, std::size_t fallback) noexcept {
    std::size_t const size = find_cache(caches, cpu, level, kind)
                                 .map([](CacheGroup group) noexcept { return group.size_bytes; })
                                 .value_or(0);
    return size == 0 ? fallback : size;
}

// The line of the caches of the CPU: the line of its L1 data cache, else of
// any cache of the CPU, else the fallback.
[[nodiscard]] std::size_t line_of(base_core::View<CacheGroup const> caches, CpuIndex cpu,
                                  std::size_t fallback) noexcept {
    std::uint32_t const l1 = find_cache(caches, cpu, CacheLevel{1}, CacheKind::Data)
                                 .map([](CacheGroup group) noexcept { return group.line_bytes; })
                                 .value_or(0);
    if (l1 != 0) return l1;
    for (CacheGroup const& group : caches) {
        if (group.cpus.holds(cpu) && group.line_bytes != 0) return group.line_bytes;
    }
    return fallback;
}

// The entry of a CPU whose package id the probe has not read.  A read id is
// a non-negative int, so it never reaches this value.
constexpr std::uint32_t kUnreadPackage = 0xFFFFFFFF;

// The packages that the probe fills, in ascending order of id (the packages).
// The first count slots hold the packages.  The root is the root of the
// sysfs tree of the probe.  id_of_cpu keeps the package id of each CPU after
// its one read, with one entry for each CPU id below cpu_capacity.
struct PackageTable {
    Topology::Package (&slots)[Topology::package_capacity];
    PathBuilder const& root;
    base_core::HeapArray<std::uint32_t> id_of_cpu{};
    std::size_t count = 0;
    bool is_refused = false;
};

// The id of the package of a CPU (the packages).  The first call for a CPU
// reads its file, and each later call gives the kept id, so the probe reads
// the file of each CPU one time.
[[nodiscard]] std::size_t package_of_cpu_(PackageTable& table, CpuIndex cpu) noexcept {
    std::uint32_t const kept =
        *table.id_of_cpu.view().get(cpu.raw()).expect("a CPU of a mask has an entry of the table");
    if (kept != kUnreadPackage) return kept;
    Value const package_text = read_value(PathBuilder{table.root}
                                              .add("/devices/system/cpu/cpu")
                                              .add_number(cpu.raw())
                                              .add("/topology/physical_package_id"));
    ParsedInt const package = parse_leading_int(package_text.text());
    std::uint32_t const id = package.is_number && package.value > 0 ? static_cast<std::uint32_t>(package.value) : 0;
    table.id_of_cpu.set(cpu.raw(), id);
    return id;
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
// The pairs go into one sorted array of keys, one key for each CPU with a
// core id, and the count of distinct keys is the count of the cores.  The
// keys of one package are adjacent, so the same walk gives each package its
// threads and its cores (the packages).  Zero when no CPU gives a core id.
// Complexity: n log n in the CPUs.
[[nodiscard, gnu::noinline]] std::size_t count_cores_and_packages_(Alloc alloc, PathBuilder const& root,
                                                                   AffinityMask const& cpus,
                                                                   PackageTable& table) noexcept {
    // A slot of no CPU holds kNoKey, which sorts after each key: a package id
    // is below 2^31, so a key is below 2^63.
    constexpr std::uint64_t kNoKey = ~std::uint64_t{0};
    base_core::HeapArray<std::uint64_t> keys = base_core::mint_heap_array(
        alloc,
        base_core::HeapCount<std::uint64_t>::expect_fits(cpus.popcount(), "at most cpu_capacity CPUs fit a layout"),
        kNoKey);
    std::size_t filled = 0;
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
        keys.set(filled, (package_id << 32) | static_cast<std::uint32_t>(core.value));
        ++filled;
    }
    base_core::HeapArray<std::uint64_t> scratch =
        base_core::mint_heap_array(alloc, base_core::HeapCount<std::uint64_t>::of(keys), kNoKey);
    keys = base_core::with_mut(std::move(keys), [&scratch](auto elements) noexcept {
        scratch = base_core::with_mut(std::move(scratch), [&elements](auto room) noexcept {
            base_core::sort_stably(std::move(elements), std::move(room), base_core::Ascending{})
                .expect("a sort of the keys with a scratch of the same count");
        });
    });
    std::size_t cores = 0;
    std::uint64_t previous = kNoKey;
    for (std::uint64_t const key : keys.view()) {
        if (key == kNoKey) break;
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

// The L3 groups are the L3 caches of the cache table, in the order of their
// first CPU.  Each CPU also places its group in a package (the packages): the
// first CPU of the group gives the package, and a group counts one time.  No
// group when no CPU gives an L3.  Complexity: linear in the CPUs times the
// caches.
[[nodiscard, gnu::noinline]] L3Groups l3_groups_of_(Alloc alloc, base_core::View<CacheGroup const> caches,
                                                    AffinityMask const& cpus, PackageTable& table) noexcept {
    L3Groups groups{.slots = base_core::mint_heap_array(alloc,
                                                        base_core::HeapCount<AffinityMask>::expect_fits(
                                                            cpus.popcount(), "at most cpu_capacity CPUs fit a layout"),
                                                        AffinityMask{})};
    for (CacheGroup const& cache : caches) {
        if (cache.level != CacheLevel{3} || cache.kind == CacheKind::Instruction) continue;
        if (groups.count == groups.slots.size()) break;
        groups.slots.set(groups.count, cache.cpus);
        ++groups.count;
    }
    base_core::HeapArray<std::uint8_t> is_placed =
        base_core::mint_heap_array(alloc,
                                   base_core::HeapCount<std::uint8_t>::expect_fits(
                                       groups.count, "the L3 groups of at most cpu_capacity CPUs fit a layout"),
                                   std::uint8_t{0});
    for (CpuIndex const cpu : cpus) {
        std::size_t position = 0;
        for (AffinityMask const& group : groups.slots.view()) {
            if (position == groups.count) break;
            if (group.holds(cpu)) {
                bool const is_new = *is_placed.view().get(position).expect("a flag of each group") == 0;
                is_placed.set(position, std::uint8_t{1});
                place_l3_group_(cpu, *group.begin(), is_new, table);
                break;
            }
            ++position;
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
                                                           NodeNumbers const& nodes, PackageTable& table,
                                                           ListRefusal& refusal) noexcept {
    NumaTables tables{};
    std::size_t const count = nodes.size();
    if (count == 0) return tables;

    tables.node_ids = base_core::mint_heap_array(
        alloc, base_core::HeapCount<NumaNodeId>::expect_fits(count, "at most kMaxNumaNodes nodes fit a layout"),
        NumaNodeId::constant<0>());
    tables.cores_on_node = base_core::mint_heap_array(
        alloc, base_core::HeapCount<AffinityMask>::expect_fits(count, "at most kMaxNumaNodes nodes fit a layout"),
        AffinityMask{});
    tables.distance =
        base_core::mint_heap_array(alloc,
                                   base_core::HeapCount<NumaDistance>::expect_fits(
                                       count * count, "the distances of at most kMaxNumaNodes nodes fit a layout"),
                                   kRemoteDistance);

    std::size_t position = 0;
    for (std::uint8_t const node : nodes.view()) {
        PathBuilder const node_dir = PathBuilder{root}.add("/devices/system/node/node").add_number(node);
        tables.node_ids.set(position, NumaNodeId::check(node).expect("a listed node lies below the count"));
        Value const cpulist_text = read_value(PathBuilder{node_dir}.add("/cpulist"));
        AffinityMask const cpus_on_node = cpus_or_refusal(cpulist_text.text(), refusal);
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

// The set of the list file at path, or the empty set when the file does not
// read or holds no list.  A CPU past the capacity of a mask marks the
// refusal.
[[nodiscard]] AffinityMask cpus_of_file(PathBuilder const& file, ListRefusal& refusal) noexcept {
    Value const text = read_value(file);
    return cpus_or_refusal(text.text(), refusal);
}

// The slot of each CPU in a table that each CPU id indexes, kNoSlot for no
// slot.
using SlotOfCpu = base_core::HeapArray<std::uint16_t>;

// The SMT groups of the online CPUs: the first count masks, each one the
// online CPUs of one core, and the slot of the core of each online CPU.
struct CoreTable {
    base_core::HeapArray<AffinityMask> masks{};
    std::size_t count = 0;
    SlotOfCpu slot_of_cpu{};
};

// The core of each online CPU, from its thread_siblings_list.  A CPU whose
// file does not read is a core of its own.  The lowest online CPU of a
// group leads it, so a group gets one slot, in ascending order of its lead.
// Complexity: linear in the CPUs, times the words of a mask.
[[nodiscard, gnu::noinline]] CoreTable probe_cores_(Alloc alloc, PathBuilder const& root, AffinityMask const& cpus,
                                                    ListRefusal& refusal) noexcept {
    CoreTable table{
        .masks = base_core::mint_heap_array(
            alloc,
            base_core::HeapCount<AffinityMask>::expect_fits(cpus.popcount(), "at most cpu_capacity CPUs fit a layout"),
            AffinityMask{}),
        .slot_of_cpu = base_core::mint_heap_array(alloc, base_core::HeapCount<std::uint16_t>::constant<cpu_capacity>(),
                                                  CpuFacts::kNoSlot),
    };
    for (CpuIndex const cpu : cpus) {
        AffinityMask const self = ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(AffinityMask{});
        AffinityMask const listed = cpus_of_file(PathBuilder{root}
                                                     .add("/devices/system/cpu/cpu")
                                                     .add_number(cpu.raw())
                                                     .add("/topology/thread_siblings_list"),
                                                 refusal);
        AffinityMask const online = AffinityLattice::join(AffinityLattice::meet(listed, cpus), self);
        CpuIndex const lead = online.first().value_or(cpu);
        if (lead == cpu) {
            table.masks.set(table.count, online);
            table.slot_of_cpu.set(cpu.raw(), base_core::wrapping_narrow<std::uint16_t>(table.count));
            ++table.count;
        } else {
            table.slot_of_cpu.set(cpu.raw(),
                                  *table.slot_of_cpu.view().get(lead.raw()).expect("a lead is a CPU of a mask"));
        }
    }
    return table;
}

// The groups of a list file of each CPU, such as the die list: the first count
// masks, and the slot of the group of each CPU.  A CPU whose file does not
// read has no slot.
struct ListedGroups {
    base_core::HeapArray<AffinityMask> masks{};
    std::size_t count = 0;
    SlotOfCpu slot_of_cpu{};
};

// The value of a cluster id that names no cluster, as the kernel writes it on
// a host whose firmware gives no cluster.
constexpr int kNoClusterId = 0xFFFF;

// True when a table of cpu_capacity entries gives the CPU a slot.
[[nodiscard]] bool is_slotted(SlotOfCpu const& slots, CpuIndex cpu) noexcept {
    return *slots.view().get(cpu.raw()).expect("a CPU of a mask has an entry of the table") != CpuFacts::kNoSlot;
}

// Whether the CPU has a cluster: a cluster id file whose number is a cluster.
// A file that does not read, a negative id and the id of no cluster read as no
// cluster.
[[nodiscard]] bool has_cluster_id(PathBuilder const& cpu_dir) noexcept {
    Value const id_text = read_value(PathBuilder{cpu_dir}.add("/topology/cluster_id"));
    ParsedInt const id = parse_leading_int(id_text.text());
    return id.is_number && id.value >= 0 && id.value != kNoClusterId;
}

// Which CPUs read a list of groups: each CPU, or only a CPU with a cluster id.
enum class ListReaders : std::uint8_t {
    Each,
    Clustered,
};

// The groups of the list file at leaf under the directory of each CPU, such as
// topology/die_cpus_list.  A CPU of a group already read reads no file, so
// the probe reads each list one time.  A group holds the online CPUs of its
// list and the CPU itself, in the order of the first CPU that reads it.  With
// the readers Clustered, a CPU with no cluster id reads no list.  Complexity:
// linear in the CPUs times the CPUs of each group.
[[nodiscard, gnu::noinline]] ListedGroups probe_listed_groups_(Alloc alloc, PathBuilder const& root,
                                                               AffinityMask const& cpus, base_core::CText leaf,
                                                               ListReaders readers, ListRefusal& refusal) noexcept {
    bool const needs_cluster = readers == ListReaders::Clustered;
    ListedGroups groups{
        .masks = base_core::mint_heap_array(
            alloc,
            base_core::HeapCount<AffinityMask>::expect_fits(cpus.popcount(), "at most cpu_capacity CPUs fit a layout"),
            AffinityMask{}),
        .slot_of_cpu = base_core::mint_heap_array(alloc, base_core::HeapCount<std::uint16_t>::constant<cpu_capacity>(),
                                                  CpuFacts::kNoSlot),
    };
    for (CpuIndex const cpu : cpus) {
        if (is_slotted(groups.slot_of_cpu, cpu)) continue;
        PathBuilder const cpu_dir = PathBuilder{root}.add("/devices/system/cpu/cpu").add_number(cpu.raw());
        if (needs_cluster && !has_cluster_id(cpu_dir)) continue;
        AffinityMask const listed = cpus_of_file(PathBuilder{cpu_dir}.add(leaf), refusal);
        if (listed == AffinityMask{}) continue;
        AffinityMask const self = ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(AffinityMask{});
        AffinityMask const group = AffinityLattice::join(AffinityLattice::meet(listed, cpus), self);
        std::uint16_t const slot = base_core::wrapping_narrow<std::uint16_t>(groups.count);
        groups.masks.set(groups.count, group);
        ++groups.count;
        for (CpuIndex const member : group) {
            if (!is_slotted(groups.slot_of_cpu, member)) groups.slot_of_cpu.set(member.raw(), slot);
        }
    }
    return groups;
}

// The first count masks of a table as an array of their own.
[[nodiscard]] base_core::HeapArray<AffinityMask> first_masks(Alloc alloc, base_core::View<AffinityMask const> masks,
                                                             std::size_t count) noexcept {
    base_core::HeapArray<AffinityMask> kept = base_core::mint_heap_array(
        alloc, base_core::HeapCount<AffinityMask>::expect_fits(count, "at most cpu_capacity masks fit a layout"),
        AffinityMask{});
    std::size_t position = 0;
    for (AffinityMask const& mask : masks) {
        if (position == count) break;
        kept.set(position, mask);
        ++position;
    }
    return kept;
}

// The number of a file under a directory of a CPU, or no value when the file
// does not read or holds no number of the range [0, limit).
[[nodiscard]] base_core::Option<std::uint32_t> number_of_file(PathBuilder const& file, std::uint64_t limit) noexcept {
    Value const text = read_value(file);
    ParsedSize const parsed = parse_leading_size(text.text());
    if (!parsed.is_number || parsed.value >= limit) return base_core::none;
    return base_core::narrow<std::uint32_t>(parsed.value);
}

// The traits of each online CPU: the type of its core from the CPU lists of
// the two core PMUs of a hybrid part, its capacity, and its preferred rank
// from the ranking of the AMD driver, else from the highest performance of
// CPPC.  Complexity: linear in the CPUs.
[[nodiscard, gnu::noinline]] base_core::HeapArray<CpuTraits>
probe_traits_(Alloc alloc, PathBuilder const& root, AffinityMask const& cpus, ListRefusal& refusal) noexcept {
    base_core::HeapArray<CpuTraits> traits =
        base_core::mint_heap_array(alloc, base_core::HeapCount<CpuTraits>::constant<cpu_capacity>(), CpuTraits{});
    AffinityMask const performance = cpus_of_file(PathBuilder{root}.add("/devices/cpu_core/cpus"), refusal);
    AffinityMask const efficiency = cpus_of_file(PathBuilder{root}.add("/devices/cpu_atom/cpus"), refusal);
    for (CpuIndex const cpu : cpus) {
        PathBuilder const cpu_dir = PathBuilder{root}.add("/devices/system/cpu/cpu").add_number(cpu.raw());
        CoreType const type = performance.holds(cpu) ? CoreType::Performance
                            : efficiency.holds(cpu)  ? CoreType::Efficiency
                                                     : CoreType::Uniform;
        auto const capacity_of = [](std::uint32_t raw) noexcept {
            return CpuCapacity{base_core::wrapping_narrow<std::uint16_t>(raw)};
        };
        auto const rank_of = [](std::uint32_t raw) noexcept { return PreferredRank{raw}; };
        base_core::Option<CpuCapacity> const capacity =
            number_of_file(PathBuilder{cpu_dir}.add("/cpu_capacity"), CpuTraits::kNoCapacity).map(capacity_of);
        base_core::Option<std::uint32_t> rank =
            number_of_file(PathBuilder{cpu_dir}.add("/cpufreq/amd_pstate_prefcore_ranking"), CpuTraits::kNoRank);
        if (rank.is_none()) {
            rank = number_of_file(PathBuilder{cpu_dir}.add("/acpi_cppc/highest_perf"), CpuTraits::kNoRank);
        }
        traits.set(cpu.raw(), CpuTraits{type, capacity, std::move(rank).map(rank_of)});
    }
    return traits;
}

// The mode of transparent huge pages of the file of the tree, through the one
// parse of fixy/os/ThpMode.h, or no value for a file that the probe cannot
// read or that names no mode.  A text past the capacity of the parse names no
// mode.
[[nodiscard]] Option<::fixy::pages::ThpMode> probe_thp_mode_(PathBuilder const& root) noexcept {
    Value const contents = read_value(PathBuilder{root}.add("/kernel/mm/transparent_hugepage/enabled"));
    FixedText<::fixy::pages::kThpModeTextBytes> text{};
    if (text.append(contents.text()).is_err()) return none;
    return ::fixy::pages::parse_thp_mode(::fixy::mint_tagged<::fixy::tags::source::External>(std::move(text))).ok();
}

// The sizes of the huge pages of the host, in ascending order, from the names
// of the entries of the hugepages directory, as in "hugepages-2048kB".  An
// entry of another name, and a size past the capacity of the list, give no
// size.  Complexity: linear in the entries times the sizes.
[[nodiscard]] base_core::FixedList<std::size_t, Topology::huge_page_size_capacity>
probe_huge_page_sizes_(PathBuilder const& root) noexcept {
    base_core::FixedList<std::size_t, Topology::huge_page_size_capacity> sizes{};
    PathBuilder const directory = PathBuilder{root}.add("/kernel/mm/hugepages");
    if (!directory.is_whole()) return sizes;
    auto visit_entry = [&sizes](os_door::DirectoryEntry const& listed) noexcept {
        base_core::TextView const entry = listed.name().view();
        base_core::TextView const head{"hugepages-"};
        base_core::TextView const tail{"kB"};
        bool const is_named = entry.size() > head.size() + tail.size() && base_core::starts_with(entry, head)
                           && base_core::ends_with(entry, tail);
        if (!is_named) return os_door::Visit::proceed;
        base_core::TextView const digits =
            entry.suffix_after(head.size()).prefix_up_to(entry.size() - head.size() - tail.size());
        ParsedInt const kilobytes = parse_leading_int(digits);
        std::size_t const count = kilobytes.is_number && kilobytes.used == digits.size()
                                    ? base_core::narrow<std::size_t>(kilobytes.value).value_or(0)
                                    : 0;
        std::size_t bytes = 0;
        bool const is_size = count > 0 && !__builtin_mul_overflow(count, std::size_t{1024}, &bytes);
        if (!is_size || sizes.size() == Topology::huge_page_size_capacity) return os_door::Visit::proceed;
        std::size_t position = 0;
        for (std::size_t const held : sizes.view()) {
            if (held >= bytes) break;
            ++position;
        }
        bool const is_inserted = base_core::Index<Topology::huge_page_size_capacity>::check(position).match(
            [&sizes, bytes](base_core::Index<Topology::huge_page_size_capacity> at) noexcept {
                return sizes.insert(at, bytes).is_ok();
            },
            [] noexcept { return false; });
        CRUCIBLE_FATAL_INVARIANT(is_inserted);
        return os_door::Visit::proceed;
    };
    static_cast<void>(visit_sorted_entries(directory, visit_entry));
    return sizes;
}

// The facts of the map and the level order of the host.
struct CpuMap {
    base_core::HeapArray<CpuFacts> facts{};
    LevelOrder level_order = LevelOrder::L3InNode;
};

// The slot of each CPU of the groups in a table of cpu_capacity entries:
// the position of the group of the CPU, or kNoSlot.  Complexity: linear in
// the CPUs of the groups.
[[nodiscard]] SlotOfCpu slots_of_groups(Alloc alloc, base_core::View<AffinityMask const> groups) noexcept {
    SlotOfCpu slots = base_core::mint_heap_array(alloc, base_core::HeapCount<std::uint16_t>::constant<cpu_capacity>(),
                                                 CpuFacts::kNoSlot);
    std::uint16_t position = 0;
    for (AffinityMask const& group : groups) {
        for (CpuIndex const cpu : group) {
            slots.set(cpu.raw(), position);
        }
        ++position;
    }
    return slots;
}

// The entry of a CPU in a table of cpu_capacity entries, or no value for
// kNoSlot.
[[nodiscard]] base_core::Option<std::uint16_t> slot_at(SlotOfCpu const& slots, CpuIndex cpu) noexcept {
    std::uint16_t const raw = *slots.view().get(cpu.raw()).expect("a CPU of a mask has an entry of the table");
    if (raw == CpuFacts::kNoSlot) return base_core::none;
    return base_core::Option<std::uint16_t>::some(raw);
}

// The slot of a table of cpu_capacity entries as an Option of its type.
template <class Slot>
[[nodiscard]] base_core::Option<Slot> typed_slot_at(SlotOfCpu const& slots, CpuIndex cpu) noexcept {
    return slot_at(slots, cpu).map([](std::uint16_t raw) noexcept { return Slot{raw}; });
}

// Notes that value goes with key in a table of firsts: the first value of the
// key, or kNoSlot.  False when the key had another value before.
[[nodiscard]] bool keeps_first(SlotOfCpu& firsts, std::uint16_t key, std::uint16_t value) noexcept {
    std::uint16_t const first = *firsts.view().get(key).expect("a key is below the size of its table");
    if (first == CpuFacts::kNoSlot) {
        firsts.set(key, value);
        return true;
    }
    return first == value;
}

// The level order of the host: whether each L3 group lies in one node, or
// each node in one L3 group.  A CPU that lacks one of the two facts says
// nothing.  Complexity: linear in the CPUs.
[[nodiscard]] LevelOrder level_order_of(Alloc alloc, base_core::View<CpuFacts const> facts,
                                        AffinityMask const& cpus) noexcept {
    SlotOfCpu node_of_l3 = base_core::mint_heap_array(
        alloc, base_core::HeapCount<std::uint16_t>::constant<cpu_capacity>(), CpuFacts::kNoSlot);
    SlotOfCpu l3_of_node = base_core::mint_heap_array(
        alloc, base_core::HeapCount<std::uint16_t>::constant<kMaxNumaNodes>(), CpuFacts::kNoSlot);
    bool is_l3_in_node = true;
    bool is_node_in_l3 = true;
    for (CpuIndex const cpu : cpus) {
        CpuFacts const& one = *facts.get(cpu.raw()).expect("a CPU of a mask has facts");
        for (NumaNodeId const held : one.node()) {
            std::uint16_t const node = base_core::wrapping_narrow<std::uint16_t>(held.raw());
            for (L3Slot const l3 : one.l3()) {
                is_l3_in_node = keeps_first(node_of_l3, l3.raw(), node) && is_l3_in_node;
                is_node_in_l3 = keeps_first(l3_of_node, node, l3.raw()) && is_node_in_l3;
            }
        }
    }
    if (is_l3_in_node) return LevelOrder::L3InNode;
    if (is_node_in_l3) return LevelOrder::NodeInL3;
    return LevelOrder::LevelsCross;
}

// The map of the online CPUs, from the tables that the probe committed.  The
// package of a CPU is the position of its package in the table, or no value
// when the probe refused the packages.  Complexity: quadratic in the CPUs for
// the level order, one time at the probe.
[[nodiscard, gnu::noinline]] CpuMap build_cpu_map_(Alloc alloc, AffinityMask const& cpus, CoreTable const& cores,
                                                   base_core::View<AffinityMask const> l3_groups,
                                                   base_core::View<NumaNodeId const> node_ids,
                                                   base_core::View<AffinityMask const> cores_on_node,
                                                   PackageTable& table, AffinityMask const& isolated,
                                                   AffinityMask const& nohz_full) noexcept {
    CpuMap map{.facts = base_core::mint_heap_array(alloc, base_core::HeapCount<CpuFacts>::constant<cpu_capacity>(),
                                                   CpuFacts{})};
    SlotOfCpu const l3_of = slots_of_groups(alloc, l3_groups);
    SlotOfCpu const node_position_of = slots_of_groups(alloc, cores_on_node);
    for (CpuIndex const cpu : cpus) {
        base_core::Option<PackageSlot> package{};
        if (!table.is_refused) {
            std::size_t const position = package_position_(table, package_of_cpu_(table, cpu));
            if (position < table.count) {
                package = base_core::Option<PackageSlot>::some(
                    PackageSlot{base_core::wrapping_narrow<std::uint16_t>(position)});
            }
        }
        base_core::Option<NumaNodeId> node{};
        for (std::uint16_t const position : slot_at(node_position_of, cpu)) {
            node = base_core::Option<NumaNodeId>::some(
                *node_ids.get(position).expect("the node ids hold an entry for each node"));
        }
        map.facts.set(cpu.raw(),
                      CpuFacts{typed_slot_at<CoreSlot>(cores.slot_of_cpu, cpu), typed_slot_at<L3Slot>(l3_of, cpu),
                               std::move(package), node, isolated.holds(cpu) ? Isolation::Isolated : Isolation::Shared,
                               nohz_full.holds(cpu) ? Tick::NohzFull : Tick::Periodic});
    }
    map.level_order = level_order_of(alloc, map.facts.view(), cpus);
    return map;
}

}  // namespace

}  // namespace topology_detail

Topology::Topology(::foundation::effects::cap::Alloc alloc, ::foundation::effects::cap::IO io,
                   ::foundation::effects::cap::Block block, TextView sysfs_root) noexcept {
    // The online CPUs of the host, then the CPUs of the process, then one
    // CPU, as the count of the standard library falls back.
    std::size_t const online = topology_detail::probe_online_cpu_count_(alloc, io, block);
    std::size_t const allowed = topology_detail::process_cpu_count_at_load;
    cores_ = online != 0 ? online : allowed != 0 ? allowed : 1;
    threads_ = cores_;

    process_cpus_ = (allowed > 0) ? allowed : threads_;

    page_size_ = topology_detail::probe_page_size_();

    topology_detail::PathBuilder const root{alloc, io, block, sysfs_root};
    thp_mode_ = topology_detail::probe_thp_mode_(root);
    hugepage_2mb_ = thp_mode_.is_some_and(
        [](::fixy::pages::ThpMode mode) noexcept { return ::fixy::pages::gives_huge_pages(mode); });
    huge_page_sizes_ = topology_detail::probe_huge_page_sizes_(root);

    topology_detail::CpuNames const names = topology_detail::probe_cpu_vendor_and_model_(io, block);
    cpu_vendor_ = names.vendor;
    cpu_model_ = names.model;

    // One node with id 0, the conventional distance from a node to itself,
    // and the first CPUs of the host, as many as a mask holds.
    std::size_t const last_cpu = ::foundation::core::min(cores_, AffinityMask::kBits) - 1;
    numa_node_ids_ = mint_heap_array(alloc, HeapCount<NumaNodeId>::constant<1>(), NumaNodeId::constant<0>());
    cores_on_node_ =
        mint_heap_array(alloc, HeapCount<AffinityMask>::constant<1>(),
                        AffinityMask::range(0, ::foundation::core::narrow<std::uint16_t>(last_cpu).value_or(0)));
    numa_distance_ = mint_heap_array(alloc, HeapCount<NumaDistance>::constant<1>(), topology_detail::kLocalDistance);

    // The fallback map: the CPUs of the one fallback node, with that node as
    // their one fact.
    online_ = *cores_on_node_.view().get(0).expect("the fallback holds one node");
    present_ = online_;
    facts_ = mint_heap_array(alloc, HeapCount<CpuFacts>::constant<::foundation::algebra::lattices::cpu_capacity>(),
                             CpuFacts{});
    for (CpuIndex const cpu : online_) {
        facts_.set(cpu.raw(), CpuFacts{none, none, none, Option<NumaNodeId>::some(NumaNodeId::constant<0>()),
                                       Isolation::Shared, Tick::Periodic});
    }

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
    for (CpuFacts const& facts : facts_of(cpu)) {
        return facts.node();
    }
    return none;
}

Option<CpuFacts> Topology::facts_of(CpuIndex cpu) const noexcept {
    if (!online_.holds(cpu)) return none;
    return Option<CpuFacts>::some(*facts_.view().get(cpu.raw()).expect("a CPU of a mask has an entry of the map"));
}

Option<CacheGroup> Topology::cache_of(CpuIndex cpu, CacheLevel level, CacheKind kind) const noexcept {
    return topology_detail::find_cache(cache_groups_.view(), cpu, level, kind);
}

Option<DieSlot> Topology::die_of(CpuIndex cpu) const noexcept {
    if (!online_.holds(cpu) || cpu.raw() >= die_of_cpu_.size()) return none;
    std::uint16_t const slot = *die_of_cpu_.view().get(cpu.raw()).expect("the test above bounds the CPU");
    if (slot == CpuFacts::kNoSlot) return none;
    return Option<DieSlot>::some(DieSlot{slot});
}

Option<CpuTraits> Topology::traits_of(CpuIndex cpu) const noexcept {
    if (!online_.holds(cpu) || cpu.raw() >= traits_.size()) return none;
    return Option<CpuTraits>::some(*traits_.view().get(cpu.raw()).expect("the test above bounds the CPU"));
}

AffinityMask Topology::siblings_of(CpuIndex cpu) const noexcept {
    AffinityMask siblings{};
    for (CpuFacts const& facts : facts_of(cpu)) {
        for (CoreSlot const core : facts.core()) {
            AffinityMask const& group = *core_masks_.view().get(core.raw()).expect("a core slot names an SMT group");
            for (CpuIndex const other : group) {
                if (other == cpu) continue;
                siblings = ::foundation::algebra::lattices::AffinityLattice::join(
                    siblings, ::foundation::algebra::lattices::mask_of_cpu(other).value_or(AffinityMask{}));
            }
        }
    }
    return siblings;
}

namespace {

// True when the two CPUs have the same slot of one level.  A CPU that lacks
// the slot matches no CPU.
template <class Slot>
[[nodiscard]] bool is_same_slot(Option<Slot> const& left, Option<Slot> const& right) noexcept {
    return left.is_some_and([&right](Slot const& slot) noexcept {
        return right.is_some_and([&slot](Slot const& other) noexcept { return other == slot; });
    });
}

}  // namespace

CpuDistance Topology::distance_of(CpuIndex from, CpuIndex to) const noexcept {
    Option<CpuFacts> const left = facts_of(from);
    Option<CpuFacts> const right = facts_of(to);
    if (left.is_none() || right.is_none()) return CpuDistance::Remote;
    if (from == to) return CpuDistance::Same;
    CpuFacts const one = Option<CpuFacts>{left}.expect("the test above found the facts");
    CpuFacts const two = Option<CpuFacts>{right}.expect("the test above found the facts");
    if (is_same_slot(one.core(), two.core())) return CpuDistance::Sibling;
    bool const is_same_l3 = is_same_slot(one.l3(), two.l3());
    bool const is_same_node = one.node().is_some() && one.node() == two.node();
    if (level_order_ == LevelOrder::L3InNode) {
        if (is_same_l3) return CpuDistance::L3Group;
        if (is_same_node) return CpuDistance::Node;
    } else {
        if (is_same_node) return CpuDistance::Node;
        if (is_same_l3) return CpuDistance::L3Group;
    }
    if (is_same_slot(one.package(), two.package())) return CpuDistance::Package;
    return CpuDistance::Remote;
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

    PathBuilder const root{alloc, io, block, sysfs_root};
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

    // The probe reads the caches of each CPU, so a part whose groups differ,
    // such as one with stacked cache on one die, gives each cache its own
    // size.  The scalar sizes are the sizes of the caches of the first CPU.
    // A CPU with no cache directory keeps the fallback sizes, and the probe
    // goes on to the cores, the L3 groups and the NUMA nodes.  The probe reads
    // each list of the tree before it writes a fact of the topology, so a list
    // that names a CPU past the capacity of a mask refuses the whole tree.
    // The slots of the packages are written early, but packages() shows them
    // only after the count of the packages is written below.
    CpuIndex const first_cpu = *cpus.begin();
    ListRefusal refusal{};
    base_core::HeapArray<CacheGroup> caches = probe_cache_table_(alloc, root, cpus, refusal);
    CoreTable core_table = probe_cores_(alloc, root, cpus, refusal);
    // The first list names the CPUs of isolcpus.  The root of the cgroups lists the
    // CPUs of each isolated partition, and a container does not see that file.
    AffinityMask const isolated = ::foundation::algebra::lattices::AffinityLattice::meet(
        cpus, ::foundation::algebra::lattices::AffinityLattice::join(
                  cpus_of_file(PathBuilder{root}.add("/devices/system/cpu/isolated"), refusal),
                  cpus_of_file(PathBuilder{root}.add("/fs/cgroup/cpuset.cpus.isolated"), refusal)));
    AffinityMask const nohz_full = ::foundation::algebra::lattices::AffinityLattice::meet(
        cpus, cpus_of_file(PathBuilder{root}.add("/devices/system/cpu/nohz_full"), refusal));
    ListedGroups die_groups =
        probe_listed_groups_(alloc, root, cpus, "/topology/die_cpus_list", ListReaders::Each, refusal);
    ListedGroups cluster_groups =
        probe_listed_groups_(alloc, root, cpus, "/topology/cluster_cpus_list", ListReaders::Clustered, refusal);
    base_core::HeapArray<CpuTraits> traits = probe_traits_(alloc, root, cpus, refusal);
    AffinityMask const present = cpus_of_file(PathBuilder{root}.add("/devices/system/cpu/present"), refusal);

    PackageTable table{
        .slots = packages_,
        .root = root,
        .id_of_cpu = base_core::mint_heap_array(alloc, base_core::HeapCount<std::uint32_t>::constant<cpu_capacity>(),
                                                kUnreadPackage),
    };
    const std::size_t physical_cores = count_cores_and_packages_(alloc, root, cpus, table);
    L3Groups groups = l3_groups_of_(alloc, caches.view(), cpus, table);
    NumaTables numa = probe_numa_tables_(alloc, root, nodes, table, refusal);
    if (refusal.is_cpu_past_capacity) {
        source_ = Source::CpuPastCapacity;
        return;
    }

    // Sysfs beats the count of the online CPUs when CPUs have been unplugged,
    // but only because `enumerate_cpus_` filters on `cpuN/online`.  The
    // directory glob on its own counts unplugged CPUs.
    threads_ = cpus.popcount();
    l1d_ = size_at(caches.view(), first_cpu, CacheLevel{1}, CacheKind::Data, l1d_);
    l1i_ = size_at(caches.view(), first_cpu, CacheLevel{1}, CacheKind::Instruction, l1i_);
    l2_ = size_at(caches.view(), first_cpu, CacheLevel{2}, CacheKind::Data, l2_);
    l3_ = size_at(caches.view(), first_cpu, CacheLevel{3}, CacheKind::Data, l3_);
    line_ = line_of(caches.view(), first_cpu, line_);
    cache_groups_ = std::move(caches);
    if (physical_cores != 0) {
        cores_ = physical_cores;
    }
    if (groups.count != 0) {
        l3_groups_ = std::move(groups.slots);
        l3_group_count_ = groups.count;
    }
    if (die_groups.count != 0) {
        dies_ = first_masks(alloc, die_groups.masks.view(), die_groups.count);
        die_of_cpu_ = std::move(die_groups.slot_of_cpu);
        die_source_ = DieSource::Sysfs;
    } else {
        dies_ = first_masks(alloc, l3_groups(), l3_group_count_);
        die_of_cpu_ = slots_of_groups(alloc, dies_.view());
        die_source_ = DieSource::L3Groups;
    }
    clusters_ = first_masks(alloc, cluster_groups.masks.view(), cluster_groups.count);
    traits_ = std::move(traits);
    present_ = ::foundation::algebra::lattices::AffinityLattice::join(present, cpus);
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

    CpuMap map = build_cpu_map_(alloc, cpus, core_table, l3_groups(), numa_node_ids_.view(), cores_on_node_.view(),
                                table, isolated, nohz_full);
    facts_ = std::move(map.facts);
    online_ = cpus;
    core_masks_ = std::move(core_table.masks);
    isolated_ = isolated;
    nohz_full_ = nohz_full;
    level_order_ = map.level_order;

    source_ = Source::Sysfs;
}

namespace {

// The levels of the key of a steal order, from coarse to fine: the package,
// the coarse middle level, the fine middle level and the core.
inline constexpr std::size_t kLevelCount = 4;

// The bits of each field of the key of a worker.  The CPU takes the low ten
// bits, the core and the two middle levels eleven bits each, and the package
// seven bits, so the key fits in 50 bits.
inline constexpr unsigned kCpuBits = 10;
inline constexpr unsigned kSlotBits = 11;

// The field of one level of a worker, and whether the worker has the fact of
// the level.  A level that the order drops has the field 0 for each worker.
struct LevelField {
    std::uint64_t value = 0;
    bool is_known = false;
};

// The field of a slot, or the field of no fact.
template <class Slot>
[[nodiscard]] LevelField field_of(Option<Slot> const& slot) noexcept {
    LevelField field{};
    for (Slot const held : slot) {
        field = LevelField{.value = held.raw(), .is_known = true};
    }
    return field;
}

// The field of a node, or the field of no fact.
[[nodiscard]] LevelField field_of_node(Option<NumaNodeId> node) noexcept {
    for (NumaNodeId const held : node) {
        return LevelField{.value = wrapping_narrow<std::uint8_t>(held.raw()), .is_known = true};
    }
    return LevelField{};
}

// The fields of the levels of one worker, from coarse to fine.
using LevelFields = FixedArray<LevelField, kLevelCount>;

// The fields of a worker in the level order: the package, the coarse middle
// level, the fine middle level and the core.  LevelsCross drops the L3 level.
[[nodiscard]] LevelFields fields_of(CpuFacts const& facts, LevelOrder order) noexcept {
    LevelField const node = field_of_node(facts.node());
    LevelField const l3 = field_of(facts.l3());
    LevelField const dropped{.value = 0, .is_known = true};
    LevelField const coarse = order == LevelOrder::NodeInL3 ? l3 : node;
    LevelField const fine = order == LevelOrder::L3InNode ? l3 : order == LevelOrder::NodeInL3 ? node : dropped;
    return LevelFields{field_of(facts.package()), coarse, fine, field_of(facts.core())};
}

// The key of a worker: its fields from coarse to fine and its CPU.  A field of
// no fact takes the largest value of its bits, so it sorts last.
[[nodiscard]] std::uint64_t key_of(LevelFields const& fields, CpuIndex cpu) noexcept {
    std::uint64_t key = 0;
    for (LevelField const& field : fields) {
        std::uint64_t const largest = (std::uint64_t{1} << kSlotBits) - 1;
        key = (key << kSlotBits) | (field.is_known ? field.value : largest);
    }
    return (key << kCpuBits) | cpu.raw();
}

// True when two workers share each level from the coarsest to level, and
// each of them has the fact of each such level.
[[nodiscard]] bool is_same_prefix(LevelFields const& left, LevelFields const& right, std::size_t level) noexcept {
    std::size_t position = 0;
    for (Index<kLevelCount> const each : LevelFields::indices()) {
        if (position > level) break;
        LevelField const& one = left.at(each);
        LevelField const& two = right.at(each);
        if (!one.is_known || !two.is_known || one.value != two.value) return false;
        ++position;
    }
    return true;
}

// The ring that the level of a ring names: the core, the two middle levels in
// the level order, the package and all.  LevelsCross drops the fine level, so
// its range is the range of the node, and it names the node.
[[nodiscard]] StealRingNames ring_names_of(LevelOrder order) noexcept {
    CpuDistance const coarse = order == LevelOrder::NodeInL3 ? CpuDistance::L3Group : CpuDistance::Node;
    CpuDistance const fine = order == LevelOrder::L3InNode ? CpuDistance::L3Group : CpuDistance::Node;
    return StealRingNames{CpuDistance::Sibling, fine, coarse, CpuDistance::Package, CpuDistance::Remote};
}

}  // namespace

StealOrder::StealOrder(::foundation::effects::cap::Alloc alloc, Topology const& topology,
                       AffinityMask const& workers) noexcept {
    bool const is_refused = topology.source() == Topology::Source::CpuPastCapacity
                         || topology.source() == Topology::Source::NodePastCapacity;
    if (is_refused) return;
    AffinityMask const known = ::foundation::algebra::lattices::AffinityLattice::meet(workers, topology.online_cpus());
    std::size_t const count = known.popcount();

    // The keys of the workers, sorted, give the order.
    HeapArray<std::uint64_t> keys = mint_heap_array(
        alloc, HeapCount<std::uint64_t>::expect_fits(count, "at most cpu_capacity workers fit a layout"),
        std::uint64_t{0});
    std::size_t filled = 0;
    for (CpuIndex const cpu : known) {
        CpuFacts const facts = topology.facts_of(cpu).expect("a CPU of the online CPUs has facts");
        keys.set(filled, key_of(fields_of(facts, topology.level_order()), cpu));
        ++filled;
    }
    HeapArray<std::uint64_t> scratch = mint_heap_array(alloc, HeapCount<std::uint64_t>::of(keys), std::uint64_t{0});
    keys = ::foundation::core::with_mut(std::move(keys), [&scratch](auto elements) noexcept {
        scratch = ::foundation::core::with_mut(std::move(scratch), [&elements](auto room) noexcept {
            ::foundation::core::sort_stably(std::move(elements), std::move(room), ::foundation::core::Ascending{})
                .expect("a sort of the keys with a scratch of the same count");
        });
    });

    ring_names_ = ring_names_of(topology.level_order());
    order_ = mint_heap_array(
        alloc, HeapCount<CpuIndex>::expect_fits(count, "at most cpu_capacity workers fit a layout"), CpuIndex{0});
    position_of_cpu_ = mint_heap_array(
        alloc, HeapCount<std::uint16_t>::constant<::foundation::algebra::lattices::cpu_capacity>(), CpuFacts::kNoSlot);
    HeapArray<LevelFields> fields = mint_heap_array(
        alloc, HeapCount<LevelFields>::expect_fits(count, "at most cpu_capacity workers fit a layout"), LevelFields{});
    std::size_t position = 0;
    for (std::uint64_t const key : keys.view()) {
        CpuIndex const cpu{wrapping_narrow<std::uint32_t>(key & ((std::uint64_t{1} << kCpuBits) - 1))};
        order_.set(position, cpu);
        position_of_cpu_.set(cpu.raw(), wrapping_narrow<std::uint16_t>(position));
        fields.set(position, fields_of(topology.facts_of(cpu).expect("a worker has facts"), topology.level_order()));
        ++position;
    }

    // The range of each level of each worker: the run of the workers around
    // it that share each level up to that one.  The low ends come from a walk
    // up the order, and the high ends from a walk down it.  Rings run from the
    // core, level 3, to the package, level 0, and the last ring is all.
    rings_ = mint_heap_array(
        alloc, HeapCount<StealRings>::expect_fits(count, "at most cpu_capacity workers fit a layout"), StealRings{});
    View<LevelFields const> const all = fields.view();
    for (std::size_t level = 0; level < kLevelCount; ++level) {
        Index<steal_ring_count> const ring =
            Index<steal_ring_count>::check(kLevelCount - 1 - level).expect("a level names one of the first four rings");
        std::uint16_t low = 0;
        for (std::size_t index = 0; index < count; ++index) {
            bool const is_run = index > 0
                             && is_same_prefix(*all.get(index - 1).expect("the walk stays in the order"),
                                               *all.get(index).expect("the walk stays in the order"), level);
            if (!is_run) low = wrapping_narrow<std::uint16_t>(index);
            StealRings rings = *rings_.view().get(index).expect("the walk stays in the order");
            rings.low.set(ring, low);
            rings_.set(index, rings);
        }
        std::uint16_t high = wrapping_narrow<std::uint16_t>(count);
        for (std::size_t index = count; index > 0; --index) {
            bool const is_run = index < count
                             && is_same_prefix(*all.get(index - 1).expect("the walk stays in the order"),
                                               *all.get(index).expect("the walk stays in the order"), level);
            if (!is_run) high = wrapping_narrow<std::uint16_t>(index);
            StealRings rings = *rings_.view().get(index - 1).expect("the walk stays in the order");
            rings.high.set(ring, high);
            rings_.set(index - 1, rings);
        }
    }
    Index<steal_ring_count> const last =
        Index<steal_ring_count>::check(steal_ring_count - 1).expect("the ring of all workers");
    for (std::size_t index = 0; index < count; ++index) {
        StealRings rings = *rings_.view().get(index).expect("the walk stays in the order");
        rings.low.set(last, std::uint16_t{0});
        rings.high.set(last, wrapping_narrow<std::uint16_t>(count));
        rings_.set(index, rings);
    }
}

}  // namespace fixy::topology
