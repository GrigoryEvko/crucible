// The start of a program of fixy/os/Process.h: a fork, then the exec of a
// program with an argument list and an environment that the parent built.
//
// The cases start programs of the host: env prints the entries that the
// program sees, and no entry of the parent.  echo prints its arguments.  ls
// of /proc/self/fd shows the descriptors that the program holds, with
// close_range and with the close of each descriptor.  A path with no file and
// a directory give the errno of the exec in the parent.  The builders refuse a
// zero, a second entry of a name, a name that is no name, and an overflow.
// The switches of the parent reach the program as entries, and so does the
// cache root of test/scratch_dir.h.  Two threads start
// programs at the same time while they allocate, so a child that took a lock
// of the allocator after the fork would wait for ever.  cat reads its input
// of /dev/null to its end, and stop_program ends a program that sleeps.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Environment.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Effect.h>

#include "../scratch_dir.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;
using ::foundation::os::Errno;

// The context of each door of the test.
constexpr ::fixy::TestRunnerCtx kCtx{eff::testing::test()};

// The longest wait for one program of the test.
constexpr fp::WaitLimit kProgramLimit{20000};

// The checked path of a program of the host.
[[nodiscard]] fp::ProgramPath path_of(::fixy::TextView text) {
    return ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(text))
        .expect("the path of a program of the test is a sanitized path");
}

// The report of the program at path, or the error of its start.  The start
// takes the null device of a root set of the test.
[[nodiscard]] ::fixy::Result<fp::ChildReport, fp::ProgramStartError>
run_program(::fixy::TextView path, fp::ProgramArguments const& arguments, fp::ProgramEnvironment const& environment,
            fp::DescriptorClose close = fp::DescriptorClose::by_kernel) {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kCtx, ::fixy::fs::RootPlan{});
    return fp::start_program(kCtx, roots.ref(), path_of(path), arguments, environment, close)
        .and_then([](fp::ProgramChild child) noexcept -> ::fixy::Result<fp::ChildReport, fp::ProgramStartError> {
            return fp::wait_program_within(std::move(child), kProgramLimit).map_err([](Errno error) noexcept {
                return fp::ProgramStartError{.step = fp::ProgramStartStep::exec, .error = error};
            });
        });
}

// True when the program ran, exited with 0, and wrote exactly expected.
[[nodiscard]] bool has_output(::fixy::Result<fp::ChildReport, fp::ProgramStartError> const& ran,
                              ::fixy::TextView expected) {
    return ran.is_ok_and([expected](fp::ChildReport const& report) noexcept {
        return report.is_exit_with(0) && report.output() == expected;
    });
}

// True when the start failed at step with error.
[[nodiscard]] bool is_refused_with(::fixy::Result<fp::ChildReport, fp::ProgramStartError> const& ran,
                                   fp::ProgramStartStep step, Errno error) {
    return ran.is_err_and([step, error](fp::ProgramStartError const& refusal) noexcept {
        return refusal.step == step && refusal.error == error;
    });
}

// env prints the entries of its environment, one on each line, and no entry
// of the environment of the test.
[[nodiscard]] int check_sees_only_its_entries() {
    fp::ProgramEnvironment environment{};
    if (environment.set(fp::EnvironmentName{"XDG_CACHE_HOME"}, "/scratch/cache").is_err()) return 11;
    if (environment.set(fp::EnvironmentName{"CRUCIBLE_PROGRAM_PROBE"}, "1").is_err()) return 12;
    auto const ran = run_program("/usr/bin/env", fp::ProgramArguments{}, environment);
    if (!has_output(ran, "XDG_CACHE_HOME=/scratch/cache\nCRUCIBLE_PROGRAM_PROBE=1\n")) return 13;
    if (!has_output(run_program("/usr/bin/env", fp::ProgramArguments{}, fp::ProgramEnvironment{}), "")) return 14;
    return 0;
}

// echo prints its arguments in order, one space between two of them.
[[nodiscard]] int check_passes_the_arguments() {
    fp::ProgramArguments arguments{};
    if (arguments.append("first").is_err() || arguments.append("two words").is_err()) return 21;
    if (arguments.append("").is_err() || arguments.append("last").is_err()) return 22;
    if (!has_output(run_program("/usr/bin/echo", arguments, fp::ProgramEnvironment{}), "first two words  last\n")) {
        return 23;
    }
    return 0;
}

// ls of /proc/self/fd lists 0, 1, 2 and the descriptor of its own listing,
// with close_range and with the close of each descriptor.  The test holds
// open descriptors of its own, which the program does not get.
[[nodiscard]] int check_closes_the_descriptors() {
    fp::ProgramArguments arguments{};
    if (arguments.append("/proc/self/fd").is_err()) return 31;
    constexpr ::fixy::TextView kListing{"0\n1\n2\n3\n"};
    if (!has_output(run_program("/usr/bin/ls", arguments, fp::ProgramEnvironment{}), kListing)) return 32;
    auto const each =
        run_program("/usr/bin/ls", arguments, fp::ProgramEnvironment{}, fp::DescriptorClose::each_descriptor);
    if (!has_output(each, kListing)) return 33;
    return 0;
}

// A path with no file and a directory give the errno of the exec, and the
// start leaves no child.
[[nodiscard]] int check_gives_the_errno_of_the_exec() {
    auto const missing =
        run_program("/usr/bin/crucible-no-such-program", fp::ProgramArguments{}, fp::ProgramEnvironment{});
    if (!is_refused_with(missing, fp::ProgramStartStep::exec, Errno::enoent)) return 41;
    auto const directory = run_program("/usr/bin", fp::ProgramArguments{}, fp::ProgramEnvironment{});
    if (!is_refused_with(directory, fp::ProgramStartStep::exec, Errno::eacces)) return 42;
    return 0;
}

// The builders refuse a zero, a second entry of a name, a name that is no
// name, and an overflow, and keep each earlier text.
[[nodiscard]] bool is_text_refused(::fixy::Result<::fixy::Unit, fp::ProgramTextError> const& appended,
                                   fp::ProgramTextError expected) {
    return appended.is_err_and([expected](fp::ProgramTextError error) noexcept { return error == expected; });
}

[[nodiscard]] bool is_entry_refused(::fixy::Result<::fixy::Unit, fp::EnvironmentError> const& set,
                                    fp::EnvironmentError expected) {
    return set.is_err_and([expected](fp::EnvironmentError error) noexcept { return error == expected; });
}

// True when the environment holds the value expected at name.
[[nodiscard]] bool holds_value(fp::ProgramEnvironment const& environment, fp::EnvironmentName const& name,
                               ::fixy::TextView expected) {
    return environment.value_of(name).is_some_and(
        [expected](::fixy::TextView value) noexcept { return value == expected; });
}

[[nodiscard]] int check_refuses_bad_texts() {
    ::fixy::FixedText<3> with_zero{};
    with_zero.append('a').expect("three characters fit");
    with_zero.append('\0').expect("three characters fit");
    with_zero.append('b').expect("three characters fit");
    fp::ProgramArguments arguments{};
    if (!is_text_refused(arguments.append(with_zero.view()), fp::ProgramTextError::holds_zero)) return 51;
    fp::ProgramEnvironment environment{};
    fp::EnvironmentName const name{"NAME"};
    if (environment.set(name, "one").is_err()) return 52;
    if (!is_entry_refused(environment.set(name, "two"), fp::EnvironmentError::second_entry)) return 53;
    if (!is_entry_refused(environment.set(fp::EnvironmentName{"OTHER"}, with_zero.view()),
                          fp::EnvironmentError::holds_zero)) {
        return 54;
    }
    if (fp::check_environment_name("1NAME").is_some() || fp::check_environment_name("A=B").is_some()) return 55;
    if (fp::check_environment_name("").is_some() || fp::check_environment_name("NAME_2").is_none()) return 56;
    for (std::size_t index = 0; index < fp::kProgramTexts; ++index) {
        if (arguments.append("x").is_err()) return 57;
    }
    if (!is_text_refused(arguments.append("x"), fp::ProgramTextError::too_many_texts)) return 58;
    ::fixy::FixedText<4096> chunk{};
    for (std::size_t index = 0; index < 4096; ++index) {
        chunk.append('y').expect("the chunk fits its text");
    }
    fp::ProgramArguments long_arguments{};
    for (int round = 0; round < 3; ++round) {
        if (long_arguments.append(chunk.view()).is_err()) return 59;
    }
    if (!is_text_refused(long_arguments.append(chunk.view()), fp::ProgramTextError::too_many_bytes)) return 60;
    if (long_arguments.size() != 3 || !holds_value(environment, name, "one")) return 61;
    return 0;
}

// The switches of the test reach the program in the text form that the
// start-up hook reads.  The test sets a temporary directory, the two cache
// directories and the directory of the host profiles in a copy of the record
// of the process, and the two cache directories do not reach the program.
[[nodiscard]] int check_passes_the_switches() {
    ::fixy::env::Switches switches = *::fixy::env::switches();
    switches.is_warden_quiet = true;
    switches.pmu_period_software = ::fixy::some(std::uint64_t{4000});
    switches.temporary_directory = ::fixy::env::check_directory_path("/scratch/tmp");
    switches.cache_home = ::fixy::env::check_directory_path("/scratch/cache");
    switches.home = ::fixy::env::check_directory_path("/scratch/home");
    switches.host_profile_directory = ::fixy::env::check_directory_path("/scratch/profiles");
    fp::ProgramEnvironment environment{};
    if (fp::add_switches(environment, switches).is_err()) return 71;
    if (!holds_value(environment, fp::EnvironmentName{"CRUCIBLE_WARDEN_QUIET"}, "1")) return 72;
    if (!holds_value(environment, fp::EnvironmentName{"CRUCIBLE_PERF_PMU_PERIOD_SW"}, "4000")) return 73;
    if (!holds_value(environment, fp::EnvironmentName{"TMPDIR"}, "/scratch/tmp")) return 74;
    if (environment.value_of(fp::EnvironmentName{"DEBUGINFOD_URLS"}).is_some()) return 75;
    // The cache directories never pass to a program by the switches.
    if (environment.value_of(fp::EnvironmentName{"XDG_CACHE_HOME"}).is_some()) return 76;
    if (environment.value_of(fp::EnvironmentName{"HOME"}).is_some()) return 77;
    // The directory of the host profiles of a test reaches its program.
    if (!holds_value(environment, fp::EnvironmentName{"CRUCIBLE_HOST_PROFILE_DIR"}, "/scratch/profiles")) return 78;
    return 0;
}

// The cache root of scratch_dir.h puts XDG_CACHE_HOME with its path into the
// environment of a program, and env prints that entry.
[[nodiscard]] int check_passes_the_cache_home() {
    crucible::test::CacheHome const cache{kCtx};
    fp::ProgramEnvironment environment{};
    if (cache.add_to(environment).is_err()) return 101;
    ::fixy::FixedText<4200> expected{};
    expected.append("XDG_CACHE_HOME=").expect("the entry fits its text");
    expected.append(cache.path().view()).expect("the entry fits its text");
    expected.append('\n').expect("the entry fits its text");
    if (!has_output(run_program("/usr/bin/env", fp::ProgramArguments{}, environment), expected.view())) return 102;
    return 0;
}

// The count of the starts of each thread of the fork-safety case.
constexpr int kStartsPerThread = 16;

// Starts true kStartsPerThread times and allocates between the starts.  It
// gives the count of the starts that ran to the exit code 0.
[[nodiscard]] int start_while_allocating() {
    int passed = 0;
    for (int round = 0; round < kStartsPerThread; ++round) {
        ::fixy::HeapArray<std::byte> const churn =
            ::fixy::mint_heap_array(kCtx.cap().alloc, ::fixy::ElementCount{4096}, std::byte{0x5A});
        auto const ran = run_program("/usr/bin/true", fp::ProgramArguments{}, fp::ProgramEnvironment{});
        if (has_output(ran, "") && churn.size() == 4096) ++passed;
    }
    return passed;
}

// Two threads start programs and allocate at the same time.  The fork of one
// thread can come while the other holds a lock of the allocator, and the child
// makes no call that takes such a lock, so each start reaches its exec.
[[nodiscard]] int check_starts_from_two_threads() {
    auto const joined =
        ::fixy::thread::run_joined(
            ::fixy::BgDrainCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
            [] noexcept { return start_while_allocating(); }, [] noexcept { return start_while_allocating(); })
            .expect("the test starts its two threads");
    if (joined.at(::fixy::index<0>()) != kStartsPerThread || joined.at(::fixy::index<1>()) != kStartsPerThread) {
        return 81;
    }
    return 0;
}

// cat reads its input of /dev/null to its end and exits at once.  sleep
// waits, and stop_program ends it with SIGKILL.
[[nodiscard]] int check_reads_no_input_and_stops() {
    if (!has_output(run_program("/usr/bin/cat", fp::ProgramArguments{}, fp::ProgramEnvironment{}), "")) return 91;
    fp::ProgramArguments arguments{};
    if (arguments.append("1000").is_err()) return 92;
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kCtx, ::fixy::fs::RootPlan{});
    bool const is_stopped =
        fp::start_program(kCtx, roots.ref(), path_of("/usr/bin/sleep"), arguments, fp::ProgramEnvironment{})
            .match(
                [](fp::ProgramChild child) {
                    return fp::stop_program(std::move(child)).is_ok_and([](fp::ChildReport const& report) noexcept {
                        return report.is_signaled_by(fp::kLimitSignal);
                    });
                },
                [](fp::ProgramStartError) { return false; });
    if (!is_stopped) return 93;
    return 0;
}

}  // namespace

int main() {
    int failed = check_sees_only_its_entries();
    if (failed == 0) failed = check_passes_the_arguments();
    if (failed == 0) failed = check_closes_the_descriptors();
    if (failed == 0) failed = check_gives_the_errno_of_the_exec();
    if (failed == 0) failed = check_refuses_bad_texts();
    if (failed == 0) failed = check_passes_the_switches();
    if (failed == 0) failed = check_passes_the_cache_home();
    if (failed == 0) failed = check_starts_from_two_threads();
    if (failed == 0) failed = check_reads_no_input_and_stops();
    if (failed != 0) {
        ::fixy::report(::fixy::Sink::Err, "test_os_program: check {} failed\n", failed);
        return failed;
    }
    ::fixy::report(::fixy::Sink::Out, "test_os_program: passed\n");
    return 0;
}
