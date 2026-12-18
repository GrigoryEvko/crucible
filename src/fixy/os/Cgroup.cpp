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

// The path of the file name of the level path under /sys/fs/cgroup.
[[nodiscard]] core::Result<os::AbsolutePathText<kLevelPathBytes>, os::Errno> file_of_level_(core::TextView level,
                                                                                            core::CText name) noexcept {
    os::AbsolutePathText<kLevelPathBytes> file{"/sys/fs/cgroup"};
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

// The limit of the level: no value for "max" or for a level with no file
// memory.max.
[[nodiscard]] core::Result<core::Option<std::uint64_t>, os::Errno> limit_of_level_(core::IO io, core::Block block,
                                                                                   core::TextView level) noexcept {
    using Limit = core::Result<core::Option<std::uint64_t>, os::Errno>;
    CRUCIBLE_TRY(file, file_of_level_(level, core::CText{"memory.max"}));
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
    CRUCIBLE_TRY(limit, limit_of_level_(io, block, level));
    CRUCIBLE_LET_ELSE(bytes, std::move(limit), Room{core::Option<std::uint64_t>{}});
    CRUCIBLE_TRY(current, current_of_level_(io, block, level));
    return Room{core::Option<std::uint64_t>::some(bytes > current ? bytes - current : 0)};
}

}  // namespace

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
