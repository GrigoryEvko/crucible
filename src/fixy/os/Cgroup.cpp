// The memory headroom of the cgroup of the process (fixy/os/Cgroup.h).  It
// reads each file through read_file of foundation/os/File.h, so this file
// includes no system header and issues no system call of its own.

#include <fixy/os/Cgroup.h>

#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>

namespace fixy::cgroup::detail {

namespace {

// The text of a file memory.max or memory.current: a number of bytes or
// "max", and an end of line.
inline constexpr std::size_t kNumberTextBytes = 32;

constexpr os::AbsoluteCText kMembershipPath{"/proc/self/cgroup"};

// The text of the two numbers of cpu.max, and of a number of a file of cgroup v1.
inline constexpr std::size_t kCpuTextBytes = 64;

// The text of /proc/self/status, of which the line of the mask is after the first
// kilobyte.
inline constexpr std::size_t kStatusTextBytes = 4096;

constexpr os::AbsoluteCText kStatusPath{"/proc/self/status"};

// The folder of the controller cpu of cgroup v1 under /sys/fs/cgroup.  A host with
// the two controllers cpu and cpuacct in one folder has a link of this name.
constexpr core::TextView kCpuController{"/cpu"};

// The path of the file name of the level path under /sys/fs/cgroup, or under the
// folder of a controller of cgroup v1 there.
[[nodiscard]] core::Result<os::AbsolutePathText<kLevelPathBytes>, os::Errno>
file_of_level_(core::TextView level, core::CText name, core::TextView controller = core::TextView{}) noexcept {
    os::AbsolutePathText<kLevelPathBytes> file{"/sys/fs/cgroup"};
    CRUCIBLE_TRY(placed, file.append(controller));
    static_cast<void>(placed);
    if (level != core::TextView{"/"}) {
        CRUCIBLE_TRY(appended, file.append(level));
        static_cast<void>(appended);
    }
    CRUCIBLE_TRY(slash, file.append('/'));
    static_cast<void>(slash);
    CRUCIBLE_TRY(named, file.append(name));
    static_cast<void>(named);
    return file;
}

constexpr core::CText kHardLimit{"memory.max"};
constexpr core::CText kSoftLimit{"memory.high"};

// The limit of the level in the file of that name: no value for "max" or for a level with no such
// file.
[[nodiscard]] core::Result<core::Option<std::uint64_t>, os::Errno>
limit_of_level_(core::IO io, core::Block block, core::TextView level, core::CText name) noexcept {
    using Limit = core::Result<core::Option<std::uint64_t>, os::Errno>;
    CRUCIBLE_TRY(file, file_of_level_(level, name));
    core::FixedText<kNumberTextBytes> text{};
    core::Result<core::Unit, os::Errno> read = os::read_file(io, block, file.c_text(), text);
    if (read.is_err_and([](os::Errno error) noexcept { return error == os::Errno::enoent; })) {
        return Limit{core::Option<std::uint64_t>{}};
    }
    CRUCIBLE_TRY(held, std::move(read));
    static_cast<void>(held);
    return memory_limit_of(text.view());
}

// The current use of the level in bytes.
[[nodiscard]] core::Result<std::uint64_t, os::Errno> current_of_level_(core::IO io, core::Block block,
                                                                       core::TextView level) noexcept {
    CRUCIBLE_TRY(file, file_of_level_(level, core::CText{"memory.current"}));
    core::FixedText<kNumberTextBytes> text{};
    CRUCIBLE_TRY(read, os::read_file(io, block, file.c_text(), text));
    static_cast<void>(read);
    CRUCIBLE_TRY(limit, memory_limit_of(text.view()));
    return limit.match([](std::uint64_t bytes) noexcept { return core::Result<std::uint64_t, os::Errno>{bytes}; },
                       []() noexcept { return core::Result<std::uint64_t, os::Errno>{core::err(os::Errno::einval)}; });
}

// The room of the level below its limit, or no value for a level with no
// limit.  Zero when the current use passes the limit.
[[nodiscard]] core::Result<core::Option<std::uint64_t>, os::Errno> room_of_level_(core::IO io, core::Block block,
                                                                                  core::TextView level) noexcept {
    using Room = core::Result<core::Option<std::uint64_t>, os::Errno>;
    CRUCIBLE_TRY(limit, limit_of_level_(io, block, level, kHardLimit));
    CRUCIBLE_LET_ELSE(bytes, std::move(limit), Room{core::Option<std::uint64_t>{}});
    CRUCIBLE_TRY(current, current_of_level_(io, block, level));
    return Room{core::Option<std::uint64_t>::some(bytes > current ? bytes - current : 0)};
}

// The text of a file memory.stat, up to the lines of its file cache and more.
inline constexpr std::size_t kMemoryStatTextBytes = 1024;

// Reads a file of the level into the text.  False when the level has no such file,
// or when the read fails.
[[nodiscard]] bool has_read_cpu_file_(core::TextView level, core::CText name, core::TextView controller,
                                      core::FixedText<kCpuTextBytes>& text) noexcept {
    CRUCIBLE_LET_ELSE(file, file_of_level_(level, name, controller), false);
    return os::detail::read_file_floor_(file.c_text(), text).is_ok();
}

// The CPU limit of a level of cgroup v2, or no value.
[[nodiscard]] core::Option<CpuLimit> cpu_limit_of_level_(core::TextView level) noexcept {
    core::FixedText<kCpuTextBytes> text{};
    if (!has_read_cpu_file_(level, core::CText{"cpu.max"}, core::TextView{}, text)) return core::none;
    return cpu_limit_of(text.view());
}

// The CPU limit of a level of the controller cpu of cgroup v1, or no value.
[[nodiscard]] core::Option<CpuLimit> cpu_limit_of_controller_level_(core::TextView level) noexcept {
    core::FixedText<kCpuTextBytes> quota{};
    core::FixedText<kCpuTextBytes> period{};
    if (!has_read_cpu_file_(level, core::CText{"cpu.cfs_quota_us"}, kCpuController, quota)) return core::none;
    if (!has_read_cpu_file_(level, core::CText{"cpu.cfs_period_us"}, kCpuController, period)) return core::none;
    return cpu_limit_of(quota.view(), period.view());
}

// The CPU limit of the process, or no value.  A process has its limit in one of the
// two versions, so the read of the second one runs only for a process with a line of
// the controller.
[[nodiscard]] core::Option<CpuLimit> cpu_limit_of_process_() noexcept {
    core::FixedText<kMembershipTextBytes> membership{};
    if (os::detail::read_file_floor_(kMembershipPath, membership).is_err()) return core::none;
    core::Option<CpuLimit> limit{};
    for (core::TextView const path : cgroup_path_of(membership.view())) {
        limit = least_cpu_limit_(path, cpu_limit_of_level_);
    }
    if (limit.is_none()) {
        for (core::TextView const path : cpu_controller_path_of(membership.view())) {
            limit = least_cpu_limit_(path, cpu_limit_of_controller_level_);
        }
    }
    return limit;
}

}  // namespace

bool has_less_cpu_time_than_(std::uint32_t cpus) noexcept {
    CRUCIBLE_LET_ELSE(least, cpu_limit_of_process_(), false);
    return is_less_than_cpus(least, cpus);
}

// The read of the mask runs only for a process with a limit.
bool is_cpu_limited_() noexcept {
    CRUCIBLE_LET_ELSE(least, cpu_limit_of_process_(), false);
    core::FixedText<kStatusTextBytes> status{};
    if (os::detail::read_file_floor_(kStatusPath, status).is_err()) return false;
    return is_less_than_cpus(least, count_allowed_cpus(status.view()));
}

WatchedLevels watch_limits_(core::IO io, core::Block block, os::EventFiles& files) noexcept {
    core::FixedText<kMembershipTextBytes> membership{};
    if (os::read_file(io, block, kMembershipPath, membership).is_err()) return WatchedLevels{};
    CRUCIBLE_LET_ELSE(path, cgroup_path_of(membership.view()), WatchedLevels{});
    return WatchedLevels::collect(path, [io, block, &files](core::TextView level) noexcept {
        using Place = core::Option<os::EventPlace>;
        CRUCIBLE_LET_ELSE(file, file_of_level_(level, core::CText{"memory.events.local"}).ok(), Place{});
        return files.watch(io, block, file.c_text()).ok();
    });
}

bool has_memory_limit_(core::IO io, core::Block block, WatchedLevels const& levels) noexcept {
    return levels.has_limited_level([io, block](core::TextView level) noexcept {
        auto const has_number = [io, block, level](core::CText name) noexcept {
            return limit_of_level_(io, block, level, name)
                .ok()
                .is_some_and([](core::Option<std::uint64_t> const& bytes) noexcept { return bytes.is_some(); });
        };
        return has_number(kHardLimit) || has_number(kSoftLimit);
    });
}

core::Option<LevelPages> read_level_pages_(core::IO io, core::Block block, core::TextView path) noexcept {
    CRUCIBLE_LET_ELSE(file, file_of_level_(path, core::CText{"memory.stat"}).ok(), core::none);
    core::FixedText<kMemoryStatTextBytes> text{};
    if (os::read_file(io, block, file.c_text(), text).is_err()) return core::none;
    return core::some(level_pages_of(text.view()));
}

// The walk goes from the level of the process to the root, one parent at a
// time, so each step shortens the path and the walk ends.
core::Result<core::Option<core::ByteCount>, os::Errno> read_memory_headroom_(core::IO io, core::Block block) noexcept {
    using Headroom = core::Result<core::Option<core::ByteCount>, os::Errno>;
    core::FixedText<kMembershipTextBytes> membership{};
    CRUCIBLE_TRY(read, os::read_file(io, block, kMembershipPath, membership));
    static_cast<void>(read);
    CRUCIBLE_LET_ELSE(leaf, cgroup_path_of(membership.view()), Headroom{core::err(os::Errno::eopnotsupp)});
    bool has_limit = false;
    std::uint64_t least = 0;
    core::TextView path = leaf;
    for (;;) {
        CRUCIBLE_TRY(room, room_of_level_(io, block, path));
        room.match(
            [&least, &has_limit](std::uint64_t bytes) noexcept {
                least = has_limit && least < bytes ? least : bytes;
                has_limit = true;
            },
            []() noexcept {});
        bool const has_parent = parent_cgroup_of(path).match(
            [&path](core::TextView parent) noexcept {
                path = parent;
                return true;
            },
            []() noexcept { return false; });
        if (!has_parent) break;
    }
    if (!has_limit) return Headroom{core::Option<core::ByteCount>{}};
    return Headroom{core::Option<core::ByteCount>::some(core::ByteCount{least})};
}

}  // namespace fixy::cgroup::detail
