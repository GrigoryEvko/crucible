#pragma once

// The environment door of fixy: the switches of the environment of the
// process, each with its parsed type.
//
// A start-up hook of src/fixy/os/ExitHooks.cpp, the one includer of
// <stdlib.h>, reads each switch through getenv of the C library one time.
// The C library owns the environment (decision D12 of
// misc/01_10_2026_quarantine.md).  The hook
// runs before main, or in the dlopen of the shared library that holds the
// door, and no code writes the record after it.  So no later code reads the
// environment, a setenv after the start changes no switch, and each read of
// the record gives the same value for the life of the process.
//
// The record names each switch that a program of the tree reads.  A new
// switch adds one field here and one read to the hook.

#include <fixy/os/Path.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Text.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>

namespace fixy::env {

// The largest count of the characters of the path of a directory of the
// environment: TMPDIR, XDG_CACHE_HOME, HOME and CRUCIBLE_HOST_PROFILE_DIR.  A
// program makes paths under such a directory, so the bound keeps most of the
// kPathBytes characters of a path for them.
inline constexpr std::size_t kDirectoryPathBytes = 1024;

// The checked path of a directory of the environment.
using DirectoryPath = ::foundation::os::PathText<kDirectoryPathBytes>;

// The checked path of a value of a directory variable: an absolute path with
// no ".." part, of at most kDirectoryPathBytes characters.  A value that fails
// a check gives no value, so a relative XDG_CACHE_HOME counts as absent, as
// the base directory specification of XDG asks.  Complexity: linear in the
// size of the value.
[[nodiscard]] constexpr ::foundation::core::Option<DirectoryPath>
check_directory_path(::foundation::core::TextView value) noexcept {
    if (!::foundation::core::starts_with(value, "/")) return ::foundation::core::none;
    if (::fixy::sanitize::path_traversal::check_no_dotdot(value).is_err()) return ::foundation::core::none;
    DirectoryPath path{};
    if (path.append(value).is_err()) return ::foundation::core::none;
    return ::foundation::core::Option<DirectoryPath>::some(path);
}

// The bound and the step of the heap pad of a test process
// (CRUCIBLE_TEST_HEAP_PAD).  A pad below one page moves the bits of an address
// below 12, and a step of 16 bytes keeps the alignment of each later block.
inline constexpr std::size_t kTestHeapPadBound = 4096;
inline constexpr std::size_t kTestHeapPadStep = 16;

// The heap pad of a value of CRUCIBLE_TEST_HEAP_PAD: a decimal count of
// bytes above zero, below kTestHeapPadBound, and a multiple of
// kTestHeapPadStep.  Each other value gives no value, zero too.  Complexity:
// linear in the size of the value.
[[nodiscard]] constexpr ::foundation::core::Option<::foundation::core::ByteCount>
check_test_heap_pad(::foundation::core::TextView value) noexcept {
    using Pad = ::foundation::core::Option<::foundation::core::ByteCount>;
    return ::foundation::core::parse<std::size_t>(value).match(
        [](std::size_t bytes) noexcept -> Pad {
            bool const is_pad = bytes != 0 && bytes < kTestHeapPadBound && bytes % kTestHeapPadStep == 0;
            if (!is_pad) return ::foundation::core::none;
            return Pad::some(::foundation::core::ByteCount{bytes});
        },
        [](::foundation::core::ParseError) noexcept -> Pad { return ::foundation::core::none; });
}

// The DEBUGINFOD_URLS switch of a value of the variable: on when the value
// holds one character or more, and off for an empty value and for no
// variable.
[[nodiscard]] constexpr bool
has_debuginfod_server(::foundation::core::Option<::foundation::core::TextView> value) noexcept {
    return value.match([](::foundation::core::TextView text) noexcept { return text.size() != 0; },
                       [] noexcept { return false; });
}

// The brand of the record of the switches of the process.  The Ref that
// switches() gives carries it, so the Ref names the record and not the
// erased identity of each Ref of the type.
struct SwitchesBrand final {};

// The switches of the environment at the start of the process.  The record
// holds parsed values only.  A path of the record is a parsed value too: the
// hook checks the text of its variable, and the record holds the checked path
// or no value.  A switch whose variable is absent has the value of its field
// initializer.
struct Switches {
    using brand_type = SwitchesBrand;

    // CRUCIBLE_PERF_QUIET: the perf layer reports no failed load.  The
    // switch is on when its value starts with the character 1.
    bool is_perf_quiet = false;
    // CRUCIBLE_PERF_VERBOSE: the perf layer reports each step of a load and
    // the log of libbpf.  The switch is on when its value starts with the
    // character 1.
    bool is_perf_verbose = false;
    // CRUCIBLE_WARDEN_QUIET: the warden reports no knob that it skips.  The
    // switch is on when its value is the text 1.
    bool is_warden_quiet = false;
    // CRUCIBLE_WARDEN_FORCE: the warden sets a real-time class on a CPU that
    // is not isolated.  The switch is on when its value is the text 1.
    bool is_warden_forced = false;
    // DEBUGINFOD_URLS: the servers that valgrind asks for the debug
    // information of each loaded object at its start.  The switch is on when
    // the value holds one character or more (has_debuginfod_server).
    bool has_debuginfod_server = false;
    std::uint8_t pad_after_flags = 0;
    std::uint16_t pad_before_periods = 0;
    // The sample periods of the PMU events of the perf layer, each a decimal
    // number above zero.  No value stands for an absent variable, a text
    // that is no decimal number, a sign, or zero, and the caller then takes
    // the period of its event.
    //   CRUCIBLE_PERF_PMU_PERIOD_HW    the cache, branch and TLB events
    //   CRUCIBLE_PERF_PMU_PERIOD_IBS   the two events of the dynamic AMD PMU
    //   CRUCIBLE_PERF_PMU_PERIOD_SW    the software events
    ::foundation::core::Option<std::uint64_t> pmu_period_hardware{};
    ::foundation::core::Option<std::uint64_t> pmu_period_dynamic{};
    ::foundation::core::Option<std::uint64_t> pmu_period_software{};
    // CRUCIBLE_TEST_HEAP_PAD: the bytes of the block that a test process with
    // a digest line takes from the heap at its start (the heap pad of
    // src/fixy/check/Check.cpp).  The runner of repetitions sets a new value
    // for each round.  No value stands for an absent variable and for a value
    // that check_test_heap_pad refuses, and the process then takes no block.
    ::foundation::core::Option<::foundation::core::ByteCount> test_heap_pad{};
    // TMPDIR: the temporary directory of the host, which the temporary
    // directory door of fixy/os/Fs.h reads.  No value stands for an absent
    // variable and for a value that check_directory_path refuses, and the
    // door then takes /tmp.
    ::foundation::core::Option<DirectoryPath> temporary_directory{};
    // XDG_CACHE_HOME and HOME: the cache directory of the user and the home
    // directory, which the directory of the host profiles of
    // fixy/os/HostProfile.h reads.  No value stands for an absent variable and
    // for a value that check_directory_path refuses.
    ::foundation::core::Option<DirectoryPath> cache_home{};
    ::foundation::core::Option<DirectoryPath> home{};
    // CRUCIBLE_HOST_PROFILE_DIR: the directory of the host profiles, in place
    // of the one under the cache directory of the user.  The test launcher
    // gives each test an empty directory of its own in the build directory,
    // so no test reads the cache of the user.  No value stands for an absent
    // variable and for a value that check_directory_path refuses.
    ::foundation::core::Option<DirectoryPath> host_profile_directory{};
};

// The switches that the start-up hook read.  The call gives a Ref of the one
// record of the process, which has static storage and which no code writes
// after the start.  So the call copies no byte of the record, takes no lock
// and no atomic, and each thread can call it.  A caller reads a field of the
// record in place through the Ref: an Option field takes the borrow match,
// which keeps the field as it is.
[[nodiscard]] ::foundation::core::Ref<Switches const, SwitchesBrand> switches() noexcept;

}  // namespace fixy::env
