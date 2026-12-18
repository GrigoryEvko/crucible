#pragma once

// The memory headroom of the cgroup of the process (cgroup v2).
//
//   read_memory_headroom(ctx)   the least room below memory.max over the
//                               cgroup of the process and each of its
//                               ancestors, or no value when no level has a
//                               limit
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
// Files
//   /proc/self/cgroup names the cgroup of the process on its line "0::".  A
//   process of cgroup v1 alone has no such line, and the read gives
//   eopnotsupp.  The files of a level are under /sys/fs/cgroup and the path
//   of the level.  The parse of each file is a constexpr function of a text,
//   so a check file runs it at compile time: cgroup_path_of,
//   parent_cgroup_of and memory_limit_of.
//
// Gate
//   The read takes IO and Block, as the read of each small file of /proc
//   and /sys does (foundation/os/File.h).
//
// This header is in the layer X3_os of utils/rule-table.txt.  The door file
// is src/fixy/os/Cgroup.cpp.  It reads each file through read_file and
// issues no system call of its own.

#include <foundation/core/Choice.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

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

// A context that reads the files of a cgroup: one that owns IO and Block
// (gate).
template <typename Ctx>
concept CtxReadsCgroup =
    eff::CtxOwnsCapability<Ctx, eff::Effect::IO> && eff::CtxOwnsCapability<Ctx, eff::Effect::Block>;

namespace detail {

// The read of the door file, with the tags of the context.
[[nodiscard]] core::Result<core::Option<core::ByteCount>, os::Errno> read_memory_headroom_(core::IO io,
                                                                                           core::Block block) noexcept;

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

}  // namespace fixy::cgroup
