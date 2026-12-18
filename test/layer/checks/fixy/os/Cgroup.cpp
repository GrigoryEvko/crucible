// The compile-time checks of fixy/os/Cgroup.h: the parse of the files of a
// cgroup runs at compile time.

#include <fixy/os/Cgroup.h>

#include <cstdint>

namespace fixy::cgroup::detail::cgroup_self_test {

[[nodiscard]] consteval bool path_is(core::TextView text, core::TextView path) {
    return cgroup_path_of(text).is_some_and([path](core::TextView held) noexcept { return held == path; });
}

// The line "0::" names the cgroup v2 of the process, after the lines of v1
// and with no end of line.
static_assert(path_is("0::/user.slice/session-3.scope\n", "/user.slice/session-3.scope"));
static_assert(path_is("12:memory:/legacy\n0::/app\n", "/app"));
static_assert(path_is("0::/", "/"));
static_assert(cgroup_path_of("12:memory:/legacy\n").is_none());
static_assert(cgroup_path_of("").is_none());

[[nodiscard]] consteval bool parent_is(core::TextView path, core::TextView parent) {
    return parent_cgroup_of(path).is_some_and([parent](core::TextView held) noexcept { return held == parent; });
}

// The parent of a level is the text before its last "/", and the root has
// none, so a walk from each level ends at the root.
static_assert(parent_is("/user.slice/session-3.scope", "/user.slice"));
static_assert(parent_is("/user.slice", "/"));
static_assert(parent_cgroup_of("/").is_none() && parent_cgroup_of("").is_none());

[[nodiscard]] consteval bool limit_is(core::TextView text, std::uint64_t bytes) {
    return memory_limit_of(text).is_ok_and([bytes](core::Option<std::uint64_t> limit) noexcept {
        return limit.is_some_and([bytes](std::uint64_t held) noexcept { return held == bytes; });
    });
}

// memory.max holds a number of bytes or "max", and an end of line.
static_assert(limit_is("68719476736\n", 68719476736));
static_assert(limit_is("0", 0));
static_assert(memory_limit_of("max\n").is_ok_and([](core::Option<std::uint64_t> limit) noexcept {
    return limit.is_none();
}));
static_assert(memory_limit_of("-1\n").is_err() && memory_limit_of("").is_err() && memory_limit_of("12k").is_err());

}  // namespace fixy::cgroup::detail::cgroup_self_test
