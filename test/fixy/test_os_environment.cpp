// The environment door: the switches that the start-up hook reads.
//
// The CMake list of the test sets each switch of the record before the
// process starts:
//   CRUCIBLE_PERF_QUIET=10            on: a perf switch needs a leading 1
//   CRUCIBLE_PERF_VERBOSE absent      off
//   CRUCIBLE_WARDEN_QUIET=10          off: a warden switch needs the text 1
//   CRUCIBLE_WARDEN_FORCE=1           on
//   CRUCIBLE_PERF_PMU_PERIOD_HW=12345 the period 12345
//   CRUCIBLE_PERF_PMU_PERIOD_IBS=0    no period: zero turns the sampling off
//   CRUCIBLE_PERF_PMU_PERIOD_SW=-5    no period: the grammar refuses a sign
//   CRUCIBLE_TEST_HEAP_PAD=4080       the heap pad of 4080 bytes
//   TMPDIR=/var/tmp/                  the checked path /var/tmp/
//   XDG_CACHE_HOME=/var/cache/user    the checked path /var/cache/user
//   HOME=relative/home                no path: the check refuses a relative path
//   DEBUGINFOD_URLS absent            off
// The test launcher sets CRUCIBLE_HOST_PROFILE_DIR to the directory of the
// host profiles of the test in the build directory.
// The launcher of the tests drops DEBUGINFOD_URLS, so no test can set it.
// The values differ between the switches, so a hook that reads a switch
// into the field of a different switch fails a check.  The check also
// proves that the link keeps the hook, and that the hook runs before main.
// The cases of check_directory_path give the check of TMPDIR, XDG_CACHE_HOME
// and HOME each text that it refuses, and the longest path that it takes.
// The cases of has_debuginfod_server give the check of DEBUGINFOD_URLS the on
// state, which no run of a test can set, and the off state.  The cases of
// check_test_heap_pad give the check of CRUCIBLE_TEST_HEAP_PAD the two ends
// that it takes, and each text that it refuses.

#include <fixy/Core.h>
#include <fixy/os/Environment.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

[[nodiscard]] int check_switches() noexcept {
    fixy::Ref<fixy::env::Switches const, fixy::env::SwitchesBrand> const switches = fixy::env::switches();
    if (!switches->is_perf_quiet) return 1;
    if (switches->is_perf_verbose) return 2;
    if (switches->is_warden_quiet) return 3;
    if (!switches->is_warden_forced) return 4;
    std::uint64_t const period = fixy::env::switches()->pmu_period_hardware.match(
        [](std::uint64_t value) noexcept { return value; }, [] noexcept { return std::uint64_t{0}; });
    if (period != 12345) return 5;
    if (switches->pmu_period_dynamic.is_some()) return 6;
    if (switches->pmu_period_software.is_some()) return 7;
    bool const is_tmpdir_read = switches->temporary_directory.match(
        [](fixy::env::DirectoryPath const& path) noexcept {
            return path.c_text().view() == fixy::TextView{"/var/tmp/"};
        },
        [] noexcept { return false; });
    if (!is_tmpdir_read) return 8;
    bool const is_cache_home_read = switches->cache_home.match(
        [](fixy::env::DirectoryPath const& path) noexcept {
            return path.c_text().view() == fixy::TextView{"/var/cache/user"};
        },
        [] noexcept { return false; });
    if (!is_cache_home_read) return 12;
    // CMake sets HOME to a relative path, which the check refuses.
    if (switches->home.is_some()) return 13;
    // The test launcher gives the test the directory of host profiles of its
    // own in the build directory, so the test reads no cache of the user.
    bool const is_launcher_directory = switches->host_profile_directory.match(
        [](fixy::env::DirectoryPath const& path) noexcept {
            return fixy::find(path.c_text().view(), "/test-host-profiles/").is_some()
                && fixy::ends_with(path.c_text().view(), "/test_os_environment");
        },
        [] noexcept { return false; });
    if (!is_launcher_directory) return 14;
    if (switches->has_debuginfod_server) return 9;
    // Each call gives the one record of the process, and no copy of it.
    if (!fixy::same_object(fixy::env::switches(), switches)) return 10;
    std::size_t const pad = switches->test_heap_pad.match([](fixy::ByteCount bytes) noexcept { return bytes.raw(); },
                                                          [] noexcept { return std::size_t{0}; });
    if (pad != 4080) return 11;
    return 0;
}

// True when the check takes text as its path, with no change.
[[nodiscard]] bool is_taken(fixy::TextView text) noexcept {
    return fixy::env::check_directory_path(text).match(
        [text](fixy::env::DirectoryPath path) noexcept { return path.c_text().view() == text; },
        [] noexcept { return false; });
}

// True when the check refuses text.
[[nodiscard]] bool is_refused(fixy::TextView text) noexcept { return fixy::env::check_directory_path(text).is_none(); }

[[nodiscard]] int check_directory_path_cases() noexcept {
    if (!is_taken("/tmp")) return 21;
    if (!is_taken("/")) return 22;
    if (!is_taken("/a/..b/./c")) return 23;
    if (!is_refused("relative/dir")) return 24;
    if (!is_refused("")) return 25;
    if (!is_refused("/a/../b")) return 26;
    if (!is_refused("/a/..")) return 27;
    // The longest path that the check takes, and one character more.
    fixy::FixedText<fixy::env::kDirectoryPathBytes + 1> longest{};
    longest.append('/').expect("the text holds the slash");
    while (longest.size() < fixy::env::kDirectoryPathBytes) {
        longest.append('a').expect("the text holds each character");
    }
    if (!is_taken(longest.view())) return 28;
    longest.append('a').expect("the text holds one character more");
    if (!is_refused(longest.view())) return 29;
    return 0;
}

// True when the switch of DEBUGINFOD_URLS is on for the value text.
[[nodiscard]] bool is_debuginfod_on(fixy::TextView text) noexcept {
    return fixy::env::has_debuginfod_server(fixy::Option<fixy::TextView>::some(text));
}

[[nodiscard]] int check_debuginfod_cases() noexcept {
    if (fixy::env::has_debuginfod_server(fixy::none)) return 31;
    if (is_debuginfod_on("")) return 32;
    if (!is_debuginfod_on(" ")) return 33;
    if (!is_debuginfod_on("0")) return 34;
    if (!is_debuginfod_on("https://debuginfod.example.org/")) return 35;
    return 0;
}

// True when the check of the heap pad takes text as the pad of bytes bytes.
[[nodiscard]] bool is_pad_taken(fixy::TextView text, fixy::ByteCount bytes) noexcept {
    return fixy::env::check_test_heap_pad(text).match([bytes](fixy::ByteCount pad) noexcept { return pad == bytes; },
                                                      [] noexcept { return false; });
}

[[nodiscard]] int check_test_heap_pad_cases() noexcept {
    if (!is_pad_taken("16", fixy::ByteCount{16})) return 41;
    if (!is_pad_taken("4080", fixy::ByteCount{4080})) return 42;
    if (fixy::env::check_test_heap_pad("0").is_some()) return 43;
    if (fixy::env::check_test_heap_pad("8").is_some()) return 44;
    if (fixy::env::check_test_heap_pad("4096").is_some()) return 45;
    if (fixy::env::check_test_heap_pad("-16").is_some()) return 46;
    if (fixy::env::check_test_heap_pad("16x").is_some()) return 47;
    if (fixy::env::check_test_heap_pad("").is_some()) return 48;
    return 0;
}

}  // namespace

int main() {
    int failed = check_switches();
    if (failed == 0) failed = check_directory_path_cases();
    if (failed == 0) failed = check_debuginfod_cases();
    if (failed == 0) failed = check_test_heap_pad_cases();
    if (failed != 0) {
        fixy::report(fixy::Sink::Err, "test_os_environment: check {} failed\n", failed);
        return failed;
    }
    ::fixy::check::pass(kTest, "test_os_environment: passed\n");
    return 0;
}
