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

[[nodiscard]] consteval bool cpu_limit_is(core::Option<CpuLimit> limit, std::uint64_t thousandths) {
    return limit.is_some_and([thousandths](CpuLimit held) noexcept { return held == CpuLimit{thousandths}; });
}

// cpu.max holds a quota and a period, and the two files of cgroup v1 hold one number
// each.  "max" and "-1" are no limit, and neither is a text that does not parse.
static_assert(cpu_limit_is(cpu_limit_of("400000 100000\n"), 4000));
static_assert(cpu_limit_is(cpu_limit_of("50000 100000"), 500));
static_assert(cpu_limit_is(cpu_limit_of("150000\n", "100000\n"), 1500));
static_assert(cpu_limit_is(cpu_limit_of("18446744073709551615 1"), ~std::uint64_t{0}));
static_assert(cpu_limit_of("max 100000\n").is_none() && cpu_limit_of("-1\n", "100000\n").is_none());
static_assert(cpu_limit_of("400000 0\n").is_none() && cpu_limit_of("400000\n").is_none());
static_assert(cpu_limit_of("").is_none() && cpu_limit_of(" ").is_none() && cpu_limit_of("4e5 100000").is_none());

[[nodiscard]] consteval bool controller_path_is(core::TextView text, core::TextView path) {
    return cpu_controller_path_of(text).is_some_and([path](core::TextView held) noexcept { return held == path; });
}

// The line of the controller cpu can name more than one controller, and the name must be
// a whole one.  The line of cgroup v2 names no controller.  A path can hold a colon.
static_assert(controller_path_is("5:memory:/m\n4:cpu,cpuacct:/docker/ab\n0::/x\n", "/docker/ab"));
static_assert(controller_path_is("4:cpuacct,cpu:/a:b", "/a:b"));
static_assert(cpu_controller_path_of("3:cpuset:/s\n2:cpuacct:/a\n0::/cpu\n").is_none());
static_assert(cpu_controller_path_of("cpu").is_none() && cpu_controller_path_of("").is_none());

// The mask of /proc/self/status has one bit for each CPU, in groups of eight digits.
static_assert(count_allowed_cpus("Name:\tx\nCpus_allowed:\tff,0000000f\nCpus_allowed_list:\t0-3\n") == 12);
static_assert(count_allowed_cpus("Cpus_allowed:\t1") == 1 && count_allowed_cpus("Cpus_allowed_list:\t0-3\n") == 0);
static_assert(count_allowed_cpus("") == 0);

// A limit counts only when it is less than the CPUs of the mask.
static_assert(is_less_than_cpus(CpuLimit{4000}, 8) && !is_less_than_cpus(CpuLimit{4000}, 4));
static_assert(is_less_than_cpus(CpuLimit{500}, 1) && !is_less_than_cpus(CpuLimit{500}, 0));

// The least limit of a level comes from the level or from one above it.  The levels of
// this tree have the limits 8 CPUs, none and 2 CPUs, from the root down.
struct LimitOfThePlantedTree final {
    [[nodiscard]] constexpr core::Option<CpuLimit> operator()(core::TextView level) const noexcept {
        if (level == core::TextView{"/"}) return core::some(CpuLimit{8000});
        if (level == core::TextView{"/slice/app"}) return core::some(CpuLimit{2000});
        return core::none;
    }
};
static_assert(cpu_limit_is(least_cpu_limit_("/slice/app/leaf", LimitOfThePlantedTree{}), 2000));
static_assert(cpu_limit_is(least_cpu_limit_("/slice/other", LimitOfThePlantedTree{}), 8000));
static_assert(cpu_limit_is(least_cpu_limit_("/", LimitOfThePlantedTree{}), 8000));
static_assert(least_cpu_limit_("", LimitOfThePlantedTree{}).is_none());

}  // namespace fixy::cgroup::detail::cgroup_self_test
