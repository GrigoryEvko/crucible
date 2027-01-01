#pragma once

// The memory headroom of the cgroup of the process (cgroup v2), the pages of a
// level that the kernel can take, and the limit of the CPU time of the process.
//
//   read_memory_headroom(ctx)   the least room below memory.max over the
//                               cgroup of the process and each of its
//                               ancestors, or no value when no level has a
//                               limit
//   watch_limits(ctx, files)    watches the hits of the limits of each level
//   has_memory_limit(ctx, levels)
//                               true when a watched level has a limit
//   read_level_pages(ctx, path) the file cache of a level and its offered pages
//   is_cpu_limited(ctx)         true when the CPU limit of the process is less
//                               than the CPUs of its mask
//
// Headroom
//   The kernel ends a process with the OOM killer of its cgroup when a fault
//   passes memory.max of the cgroup or of an ancestor, for a store and for a
//   populate alike.  The headroom of one level is memory.max minus
//   memory.current, and zero when the current use passes the limit.  A level
//   whose memory.max is "max", or that has no file memory.max, such as the
//   root or a level with no memory controller, has no limit.  The headroom of
//   the process is the least headroom of the levels with a limit.  A broker
//   of huge pages books a span only inside the headroom, with a margin, so a
//   booking does not end the process.  The headroom is a fact of the time of
//   the read: another process of the cgroup can take the room after it.
//
// Hits of a limit
//   The kernel counts each time that the use of a level would pass its memory.max, or passes its
//   memory.high, in the file memory.events.local of the level.  A sleep on that file ends then
//   (foundation/os/EventFiles.h), at most 100 times in a second.  The count comes before the kernel looks
//   for pages to take.  When it finds none at memory.max, it ends a program, about one millisecond later.
//   The file memory.events also counts the hits of the levels below, so a neighbor at its own limit would
//   end the sleep too.  A level with no memory controller has no such file.
//   A level with the controller has the file also with no limit, and a program can write a limit at any time.
//   So the watch of a level does not tell that a hit can come, and has_memory_limit tells it for the time of
//   its call.
//
// Pages of a level
//   The kernel takes the file cache of a level and its offered pages before it ends a
//   process.  A page that a program offered stands on the lists of the file memory,
//   although it is no file cache (the offers of foundation/os/PageSource.h).  The file
//   memory.stat gives the lists and the file cache, so the rest of the lists are offered
//   pages.  A write ends an offer, but the kernel moves the page back only when it looks at
//   it in a shortage.  So the lists can hold too many offered pages.  A process that counts
//   its own offers does not know which ones the kernel took.  So the smaller one of the two
//   counts is right in both cases.
//
// CPU limit
//   A level can limit the CPU time of its processes.  Its file cpu.max holds a
//   quota and a period in microseconds, and the processes of the level run for
//   at most the quota in each period.  In cgroup v1, the files
//   cpu.cfs_quota_us and cpu.cfs_period_us of the controller cpu hold the two
//   numbers.  The limit of the process is the least one over its level and each
//   level above it.  A quota of "max" or "-1", a file that is not there, a read
//   that fails and a text that does not parse each give no limit.
//
//   A thread that spins uses up the quota, and then the kernel stops each
//   thread of the process until the next period.  So the wait facts of the
//   process hold whether the limit is less than the CPUs of the mask of the
//   process (kDozeSpin of foundation/os/WaitBudget.h).  The first mint of a
//   conversation reads the limit, and its context can own no IO.  The answer only
//   changes the length of a spin and no result, so that read takes no tag
//   (settle_cpu_allowance_ of fixy/os/SpinBudget.h).
//   The memory helper of the process takes its CPU time from the program when the
//   limit is less than two CPUs.  So it compares the limit with two CPUs as its first
//   step (the cores of fixy/os/MemoryHelper.h).  That answer changes no result
//   either, and the read takes no tag.
//
// Files
//   /proc/self/cgroup names the cgroup of the process on its line "0::".  A
//   process of cgroup v1 alone has no such line, and the read of the headroom
//   gives eopnotsupp.  The files of a level are under /sys/fs/cgroup and the
//   path of the level.  A controller of cgroup v1 has a line and a folder of
//   its own.  The parse of each file is a constexpr function of a text, so a
//   check file runs it at compile time: cgroup_path_of, cpu_controller_path_of,
//   parent_cgroup_of, memory_limit_of, number_of_line, cpu_limit_of and
//   count_allowed_cpus.
//
// Gate
//   The read takes IO and Block, as the read of each small file of /proc
//   and /sys does (foundation/os/File.h).
//
// This header is in the layer X3_os of utils/rule-table.txt.  The door file
// is src/fixy/os/Cgroup.cpp.  It reads each file through read_file and
// issues no system call of its own.

#include <foundation/Linear.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/EventFiles.h>

#include <cstddef>
#include <cstdint>

namespace fixy::cgroup {

namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace os = ::foundation::os;

// The bytes of the text of /proc/self/cgroup, with room for the lines of
// cgroup v1 beside the line of v2.
inline constexpr std::size_t kMembershipTextBytes = 4096;

// The bytes of the path of a file of a level under /sys/fs/cgroup.
inline constexpr std::size_t kLevelPathBytes = 1024;

namespace detail {

// The path of the line [first, end) of text when the line starts with "0::":
// the text after the prefix.
[[nodiscard]] constexpr core::Option<core::TextView> path_of_line_(core::TextView text, std::size_t first,
                                                                   std::size_t end) noexcept {
    constexpr std::size_t kPrefixBytes = 3;
    if (end - first < kPrefixBytes) return core::none;
    bool const is_unified = text.window(first, kPrefixBytes).is_some_and([](core::TextView prefix) noexcept {
        return prefix == core::TextView{"0::"};
    });
    if (!is_unified) return core::none;
    return text.window(first + kPrefixBytes, end - first - kPrefixBytes);
}

// The text with no end of line or blank at its end.
[[nodiscard]] constexpr core::TextView trim_line_end_(core::TextView text) noexcept {
    std::size_t kept = 0;
    std::size_t position = 0;
    for (char const character : text) {
        ++position;
        if (character != '\n' && character != ' ') kept = position;
    }
    return text.window(0, kept).value_or(core::TextView{});
}

}  // namespace detail

// The path of the cgroup v2 of the process in the text of /proc/self/cgroup:
// the text after "0::" on its line, with no end of line, such as
// "/user.slice/session-3.scope".  No value when no line starts with "0::".
// Complexity: linear in the text.
[[nodiscard]] constexpr core::Option<core::TextView> cgroup_path_of(core::TextView text) noexcept {
    std::size_t first = 0;
    std::size_t position = 0;
    for (char const character : text) {
        if (character == '\n') {
            core::Option<core::TextView> const path = detail::path_of_line_(text, first, position);
            if (path.is_some()) return path;
            first = position + 1;
        }
        ++position;
    }
    return detail::path_of_line_(text, first, position);
}

// The path of the parent of a level: the text before the last "/", and "/"
// for a child of the root.  No value for the root "/" and for a path with no
// "/".  Complexity: linear in the path.
[[nodiscard]] constexpr core::Option<core::TextView> parent_cgroup_of(core::TextView path) noexcept {
    std::size_t last_slash = path.size();
    std::size_t position = 0;
    for (char const character : path) {
        if (character == '/') last_slash = position;
        ++position;
    }
    if (last_slash == path.size() || path == core::TextView{"/"}) return core::none;
    if (last_slash == 0) return core::some(core::TextView{"/"});
    return path.window(0, last_slash);
}

// The limit that the text of a file memory.max names: no value for "max",
// the count of bytes for a number, and einval for each other text.  The end
// of line of the file is no part of the word.
[[nodiscard]] constexpr core::Result<core::Option<std::uint64_t>, os::Errno>
memory_limit_of(core::TextView text) noexcept {
    using Limit = core::Result<core::Option<std::uint64_t>, os::Errno>;
    core::TextView const word = detail::trim_line_end_(text);
    if (word == core::TextView{"max"}) return Limit{core::Option<std::uint64_t>{}};
    return core::parse<std::uint64_t>(word).match(
        [](std::uint64_t bytes) noexcept { return Limit{core::Option<std::uint64_t>::some(bytes)}; },
        [](core::ParseError) noexcept { return Limit{core::err(os::Errno::einval)}; });
}

// The number of the line of text that starts with name, such as 8 for the name
// "MemTotal:" and the line "MemTotal:       8 kB".  The name holds its separator, so
// "file " does not find the line "file_mapped 4096".  No value when no line has the
// name, or when no number that fits 64 bits comes after it.  Complexity: linear in
// the text.
[[nodiscard]] constexpr core::Option<std::uint64_t> number_of_line(core::TextView text, core::TextView name) noexcept {
    bool is_at_line_start = true;
    std::size_t position = 0;
    for (char const character : text) {
        bool const is_found =
            is_at_line_start && text.window(position, name.size()).is_some_and([name](core::TextView start) noexcept {
                return start == name;
            });
        if (is_found) {
            core::TextView const rest = text.suffix_after(position + name.size());
            std::size_t blanks = 0;
            std::size_t digits = 0;
            for (char const next : rest) {
                bool const is_digit = next >= '0' && next <= '9';
                if (!is_digit && (digits != 0 || next != ' ')) break;
                ++(is_digit ? digits : blanks);
            }
            CRUCIBLE_LET_ELSE(word, rest.window(blanks, digits), core::none);
            return core::parse<std::uint64_t>(word).ok();
        }
        is_at_line_start = character == '\n';
        ++position;
    }
    return core::none;
}

// The pages of a level that the kernel takes before it ends a process (the pages of a level).
struct LevelPages final {
    core::ByteCount cache{std::size_t{0}};
    core::ByteCount offered{std::size_t{0}};

    [[nodiscard]] friend constexpr bool operator==(LevelPages, LevelPages) noexcept = default;
};

// The pages in the text of a file memory.stat, in bytes.  The shared memory is in the count of the
// file cache, but it stands on other lists.  Locked file pages stand on no list.  So the file cache
// counts only up to the lists.  A line that is not there counts as zero.  Complexity: linear in the
// text.
[[nodiscard]] constexpr LevelPages level_pages_of(core::TextView text) noexcept {
    auto const number = [text](core::TextView name) noexcept { return number_of_line(text, name).value_or(0); };
    std::uint64_t const listed = core::saturating_add(number("inactive_file "), number("active_file "));
    std::uint64_t const cache = core::min(listed, core::saturating_sub(number("file "), number("shmem ")));
    return LevelPages{.cache = core::ByteCount{cache}, .offered = core::ByteCount{listed - cache}};
}

// The levels of the cgroup of a process whose limits a thread watches, by the place of their event files.
// Each level above the one of the process has a prefix of its path.
class WatchedLevels final {
public:
    constexpr WatchedLevels() noexcept = default;

    // The levels of a process whose own level has the path.  watch_level(path) watches the events of one
    // level and gives the place of its file, or no value.  Each step shortens the path, so the walk ends.
    // Complexity: one call for each level.
    template <class WatchLevel>
    [[nodiscard]] static constexpr WatchedLevels collect(core::TextView path, WatchLevel const& watch_level) noexcept {
        WatchedLevels levels{};
        if (levels.path_.append(path).is_err()) return WatchedLevels{};
        for (core::TextView level = path;;) {
            for (os::EventPlace const place : ::foundation::linear::call_lent(watch_level, level)) {
                levels.path_bytes_.set(place, core::wrapping_narrow<std::uint32_t>(level.size()));
                levels.places_.set(place);
            }
            CRUCIBLE_LET_ELSE(parent, parent_cgroup_of(level), levels);
            level = parent;
        }
    }

    // True when an event file of a level has the place.
    [[nodiscard]] constexpr bool has_level_at(os::EventPlace place) const noexcept { return places_.test(place); }
    // The places of the event files of all levels.
    [[nodiscard]] constexpr os::EventPlaces places() const noexcept { return places_; }
    [[nodiscard]] constexpr std::size_t size() const noexcept { return places_.size(); }

    // The path of the level whose event file has the place.
    [[nodiscard]] constexpr core::TextView path_of(os::EventPlace place) const& noexcept {
        return path_.view().prefix_up_to(path_bytes_.at(place));
    }
    void path_of(os::EventPlace place) const&& = delete("the view would point into an ended object");

    // True when is_limited(path) holds for a level.  Complexity: one call for each level up to the first such one.
    template <class IsLimited>
    [[nodiscard]] constexpr bool has_limited_level(IsLimited const& is_limited) const noexcept {
        for (os::EventPlace const place : path_bytes_.indices()) {
            if (has_level_at(place) && ::foundation::linear::call_lent(is_limited, path_of(place))) return true;
        }
        return false;
    }

private:
    core::FixedText<kLevelPathBytes> path_{};
    core::FixedArray<std::uint32_t, os::kMostEventFiles> path_bytes_{};
    os::EventPlaces places_{};
};

// The CPU time that a level gives its processes, in thousandths of a CPU (CPU
// limit).
enum class CpuLimit : std::uint64_t {
};

// The limit of a quota and a period in microseconds, the two words of cpu.max
// and the texts of the two files of cgroup v1.  No value for "max", for "-1",
// for each other text that is no number, and for a period of zero.
[[nodiscard]] constexpr core::Option<CpuLimit> cpu_limit_of(core::TextView quota, core::TextView period) noexcept {
    CRUCIBLE_LET_ELSE(time, core::parse<std::uint64_t>(detail::trim_line_end_(quota)), core::none);
    CRUCIBLE_LET_ELSE(span, core::parse<std::uint64_t>(detail::trim_line_end_(period)), core::none);
    if (span == 0) return core::none;
    return core::some(CpuLimit{core::saturating_mul(time, std::uint64_t{1000}) / span});
}

// The limit that the text of a file cpu.max names: "QUOTA PERIOD" and an end of
// line.  Complexity: linear in the text.
[[nodiscard]] constexpr core::Option<CpuLimit> cpu_limit_of(core::TextView text) noexcept {
    std::size_t quota_bytes = 0;
    for (char const character : text) {
        if (character == ' ') break;
        ++quota_bytes;
    }
    return cpu_limit_of(text.prefix_up_to(quota_bytes), text.suffix_after(quota_bytes + 1));
}

namespace detail {

// The path of the line [first, end) of text when the line names the controller
// cpu of cgroup v1: the text after the second colon of "ID:cpu,cpuacct:PATH".
[[nodiscard]] constexpr core::Option<core::TextView> cpu_path_of_line_(core::TextView text, std::size_t first,
                                                                       std::size_t end) noexcept {
    CRUCIBLE_LET_ELSE(line, text.window(first, end - first), core::none);
    std::size_t colons = 0;
    std::size_t name_first = 0;
    std::size_t position = 0;
    bool has_cpu = false;
    for (char const character : line) {
        if (character == ':' || character == ',') {
            has_cpu = has_cpu
                   || (colons == 1
                       && line.window(name_first, position - name_first).is_some_and([](core::TextView name) noexcept {
                              return name == core::TextView{"cpu"};
                          }));
            name_first = position + 1;
            colons += character == ':' ? 1U : 0U;
            if (colons == 2) return has_cpu ? core::some(line.suffix_after(name_first)) : core::none;
        }
        ++position;
    }
    return core::none;
}

}  // namespace detail

// The path of the process under the controller cpu of cgroup v1 in the text of
// /proc/self/cgroup, or no value when no line names that controller.
// Complexity: linear in the text.
[[nodiscard]] constexpr core::Option<core::TextView> cpu_controller_path_of(core::TextView text) noexcept {
    std::size_t first = 0;
    std::size_t position = 0;
    for (char const character : text) {
        if (character == '\n') {
            core::Option<core::TextView> const path = detail::cpu_path_of_line_(text, first, position);
            if (path.is_some()) return path;
            first = position + 1;
        }
        ++position;
    }
    return detail::cpu_path_of_line_(text, first, position);
}

namespace detail {

// The bits that are set in a hexadecimal digit, and zero for each other character.
[[nodiscard]] constexpr std::uint32_t count_bits_of_digit_(char digit) noexcept {
    switch (digit) {
        case '1':
        case '2':
        case '4':
        case '8':
            return 1;
        case '3':
        case '5':
        case '6':
        case '9':
        case 'a':
        case 'c':
            return 2;
        case '7':
        case 'b':
        case 'd':
        case 'e':
            return 3;
        case 'f':
            return 4;
        default:
            return 0;
    }
}

}  // namespace detail

// The count of the CPUs of the line "Cpus_allowed:" in the text of
// /proc/self/status, whose hexadecimal digits hold one bit for each CPU.  Zero
// when no line has that name.  Complexity: linear in the text.
[[nodiscard]] constexpr std::uint32_t count_allowed_cpus(core::TextView text) noexcept {
    constexpr core::TextView kName{"Cpus_allowed:"};
    std::size_t first = 0;
    std::size_t position = 0;
    std::uint32_t cpus = 0;
    bool is_in_the_mask = false;
    for (char const character : text) {
        ++position;
        if (character == '\n') {
            if (is_in_the_mask) return cpus;
            first = position;
        } else if (is_in_the_mask) {
            cpus += detail::count_bits_of_digit_(character);
        } else if (position - first == kName.size()) {
            is_in_the_mask = text.window(first, kName.size()).is_some_and([kName](core::TextView name) noexcept {
                return name == kName;
            });
        }
    }
    return cpus;
}

// True when the limit is less than the count of the CPUs.  A count of zero says
// that no read gave the mask, so no limit is less.
[[nodiscard]] constexpr bool is_less_than_cpus(CpuLimit limit, std::uint32_t cpus) noexcept {
    return limit < CpuLimit{std::uint64_t{cpus} * 1000};
}

namespace detail {

// The least limit of the level of the path and of each level above it.
// limit_of(level) gives the limit of one level, or no value.  Each step shortens
// the path, so the walk ends.
template <class LimitOfLevel>
[[nodiscard]] constexpr core::Option<CpuLimit> least_cpu_limit_(core::TextView path,
                                                                LimitOfLevel const& limit_of) noexcept {
    core::Option<CpuLimit> least{};
    for (;;) {
        for (CpuLimit const limit : ::foundation::linear::call_lent(limit_of, path)) {
            bool const is_lower = least.is_none_or([limit](CpuLimit held) noexcept { return limit < held; });
            if (is_lower) least = core::some(limit);
        }
        CRUCIBLE_LET_ELSE(parent, parent_cgroup_of(path), least);
        path = parent;
    }
}

// True when the CPU limit of the process is less than the CPUs of its mask (CPU
// limit).  Complexity: one read of a small file for each level of the path, and two
// more.
[[nodiscard]] bool is_cpu_limited_() noexcept;

// True when the CPU limit of the process is less than the time of that count of CPUs
// (CPU limit).  Complexity: one read of a small file for each level of the path, and
// one more.
[[nodiscard]] bool has_less_cpu_time_than_(std::uint32_t cpus) noexcept;

}  // namespace detail

// A context that reads the files of a cgroup: one that owns IO and Block
// (gate).
template <typename Ctx>
concept CtxReadsCgroup =
    eff::CtxOwnsCapability<Ctx, eff::Effect::IO> && eff::CtxOwnsCapability<Ctx, eff::Effect::Block>;

namespace detail {

// The read of the door file, with the tags of the context.
[[nodiscard]] core::Result<core::Option<core::ByteCount>, os::Errno> read_memory_headroom_(core::IO io,
                                                                                           core::Block block) noexcept;

[[nodiscard]] WatchedLevels watch_limits_(core::IO io, core::Block block, os::EventFiles& files) noexcept;
[[nodiscard]] bool has_memory_limit_(core::IO io, core::Block block, WatchedLevels const& levels) noexcept;
[[nodiscard]] core::Option<LevelPages> read_level_pages_(core::IO io, core::Block block, core::TextView path) noexcept;

}  // namespace detail

// The memory headroom of the cgroup of the process (headroom).  A read that
// fails gives its error, a process of cgroup v1 alone gives eopnotsupp, and
// a file that names no limit gives einval.  Complexity: two reads of a small
// file for each level of the path.
template <typename Ctx>
    requires CtxReadsCgroup<Ctx>
[[nodiscard]] core::Result<core::Option<core::ByteCount>, os::Errno> read_memory_headroom(Ctx const& ctx) noexcept {
    return detail::read_memory_headroom_(eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
                                         eff::extract_bare_from_ctx<eff::Effect::Block>(ctx));
}

// Watches the hits of the limits of the cgroup of the process through files, and gives the levels (hits of
// a limit).  The levels past kMostEventFiles stay out, and so does each level with no file of its events.
// The levels are the ones at the time of the call, so a process that moves to another cgroup watches again.
// Complexity: one open and one read for each level of the path, and one read for the process.
template <typename Ctx>
    requires CtxReadsCgroup<Ctx>
[[nodiscard]] WatchedLevels watch_limits(Ctx const& ctx, os::EventFiles& files) noexcept {
    return detail::watch_limits_(eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
                                 eff::extract_bare_from_ctx<eff::Effect::Block>(ctx), files);
}

// True when memory.max or memory.high of a watched level names a number of bytes (hits of a limit).  A file that is not
// there, a read that fails and a text that does not parse give no limit.  Complexity: at most two reads of a small file for
// each level.
template <typename Ctx>
    requires CtxReadsCgroup<Ctx>
[[nodiscard]] bool has_memory_limit(Ctx const& ctx, WatchedLevels const& levels) noexcept {
    return detail::has_memory_limit_(eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
                                     eff::extract_bare_from_ctx<eff::Effect::Block>(ctx), levels);
}

// The pages of the level at path that the kernel can take, or no value when no file tells them (the pages of
// a level).  The kernel adds the counts of each CPU for the read.  Complexity: one read of a small file.
template <typename Ctx>
    requires CtxReadsCgroup<Ctx>
[[nodiscard]] core::Option<LevelPages> read_level_pages(Ctx const& ctx, core::TextView path) noexcept {
    return detail::read_level_pages_(eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
                                     eff::extract_bare_from_ctx<eff::Effect::Block>(ctx), path);
}

// True when the CPU limit of the process is less than the CPUs of its mask (CPU limit).
// Complexity: one read of a small file for each level of the path, and two more.
template <typename Ctx>
    requires CtxReadsCgroup<Ctx>
[[nodiscard]] bool is_cpu_limited(Ctx const& /*ctx*/) noexcept {
    return detail::is_cpu_limited_();
}

}  // namespace fixy::cgroup
