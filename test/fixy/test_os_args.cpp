// The argument door of fixy/os/Args.h and its reserved arguments.  ctest runs
// the test four times, and the test launcher puts the reserved arguments of
// the run at the end of each command:
//   plain     no argument.  The run also starts the test again as a child with
//             the one argument --no-reserved-arguments and no reserved
//             argument, as a person runs a test by hand
//   given     the three arguments "one", "" and "three four"
//   reserved  the argument "one", then --crucible-heap-pad=64 and
//             --crucible-temporary-directory=/tmp/crucible-reserved, which
//             come before the reserved arguments of the launcher
//   inner     the argument --crucible-heap-pad=64 before the argument "two",
//             so it is no reserved argument
// Each run reads the arguments through Args: the count, each text, the empty
// value past the count, and the loop.  args() shows no reserved argument of
// the run of reserved arguments at the end, and reserved_argument gives the
// value of the first of its name there.  The child reads the defaults of the
// absent arguments: no heap pad, and a temporary directory of the test that
// the door makes beneath /tmp and removes at its end.  The run plain also
// reads the checks of the values: the path of a directory and the heap pad.

#include "../scratch_dir.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Args.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PathText.h>
#include <foundation/os/RootSet.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
namespace fp = ::fixy::process;
namespace os = ::fixy::os;

// The context of each check and each door of the test.
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The argument of the child of the run plain.
constexpr ::fixy::TextView kChildMode{"--no-reserved-arguments"};

// The longest wait for the child.
constexpr fp::WaitLimit kChildLimit{20000};

// True when the argument at position of arguments is text.
[[nodiscard]] bool is_argument(os::Args const& arguments, std::size_t position, ::fixy::TextView text) noexcept {
    return arguments.get(position).is_some_and(
        [text](::fixy::CText argument) noexcept { return argument.view() == text; });
}

// True when no argument that args() shows starts with the start of a
// reserved argument, from the position first on.
[[nodiscard]] bool shows_no_reserved_argument(os::Args const& arguments, std::size_t first) noexcept {
    for (std::size_t position = first; position < arguments.size(); ++position) {
        bool const is_reserved = arguments.get(position).is_some_and(
            [](::fixy::CText argument) noexcept { return ::fixy::starts_with(argument.view(), "--crucible-"); });
        if (is_reserved) return false;
    }
    return true;
}

// The count, the texts and the loop of the arguments.
void check_the_view(os::Args const& arguments) noexcept {
    ::fixy::TextView const program = arguments.get(0).expect("the C runtime gives main the name of the program").view();
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::ends_with(program, ::fixy::TextView{"test_os_args"})
                                    || ::fixy::ends_with(program, ::fixy::TextView{"/exe"}));
    CRUCIBLE_TEST_ASSERT(kTest, arguments.get(arguments.size()).is_none());
    std::size_t count = 0;
    std::size_t characters = 0;
    for (::fixy::CText const argument : arguments) {
        ++count;
        characters += argument.size();
    }
    CRUCIBLE_TEST_ASSERT(kTest, count == arguments.size());
    CRUCIBLE_TEST_ASSERT(kTest, characters >= program.size());
}

// True when the check takes text as its path, with no change.
[[nodiscard]] bool is_taken(::fixy::TextView text) noexcept {
    return os::check_directory_path(text).is_some_and(
        [text](os::DirectoryPath const& path) noexcept { return path.c_text().view() == text; });
}

// The check of the path of a directory of a reserved argument takes an
// absolute path with no ".." part of at most kDirectoryPathBytes characters,
// and refuses a relative path, an empty text, a ".." part and a path of one
// character more.
void check_the_directory_path() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, is_taken("/tmp") && is_taken("/") && is_taken("/a/..b/./c"));
    CRUCIBLE_TEST_ASSERT(kTest, os::check_directory_path("relative/dir").is_none());
    CRUCIBLE_TEST_ASSERT(kTest, os::check_directory_path("").is_none());
    CRUCIBLE_TEST_ASSERT(kTest, os::check_directory_path("/a/../b").is_none());
    CRUCIBLE_TEST_ASSERT(kTest, os::check_directory_path("/a/..").is_none());
    ::fixy::FixedText<os::kDirectoryPathBytes + 1> longest{};
    longest.append('/').expect("the text holds the slash");
    while (longest.size() < os::kDirectoryPathBytes) {
        longest.append('a').expect("the text holds each character");
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_taken(longest.view()));
    longest.append('a').expect("the text holds one character more");
    CRUCIBLE_TEST_ASSERT(kTest, os::check_directory_path(longest.view()).is_none());
}

// True when the check of the heap pad takes text as the pad of bytes bytes.
[[nodiscard]] bool is_pad_taken(::fixy::TextView text, ::fixy::ByteCount bytes) noexcept {
    return os::check_test_heap_pad(text).is_some_and([bytes](::fixy::ByteCount pad) noexcept { return pad == bytes; });
}

// The check of the heap pad takes a decimal count above zero, below
// kTestHeapPadBound and a multiple of kTestHeapPadStep, and refuses each
// other text.
void check_the_heap_pad() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, is_pad_taken("16", ::fixy::ByteCount{16}));
    CRUCIBLE_TEST_ASSERT(kTest, is_pad_taken("4080", ::fixy::ByteCount{4080}));
    for (::fixy::TextView const refused : ::fixy::FixedArray<::fixy::TextView, 6>{"0", "8", "4096", "-16", "16x", ""}) {
        CRUCIBLE_TEST_ASSERT(kTest, os::check_test_heap_pad(refused).is_none());
    }
}

// True when an entry is at the absolute path, which the test reads through
// the open of a directory as the root of a set of the test that plans the
// path (open_planned_root of test/scratch_dir.h).
[[nodiscard]] bool is_directory(::fixy::TextView path) noexcept {
    return ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(path))
        .ok()
        .is_some_and([](::fixy::AbsolutePath const& checked) noexcept {
            return ::crucible::test::open_planned_root<fs::read_root_rights>(kTest, checked).is_ok();
        });
}

// The child of the run plain, which has no reserved argument: each reserved
// argument is absent, so the test takes no heap pad, and the temporary
// directory of the root set of a test is /tmp.  The temporary directory door
// makes the directory of the test beneath /tmp, and the end of its owner
// removes it.
[[nodiscard]] int run_with_no_reserved_argument() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, os::reserved_argument(os::ReservedArgument::heap_pad).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, os::reserved_argument(os::ReservedArgument::temporary_directory).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, os::reserved_argument(os::ReservedArgument::host_profile_directory).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, os::reserved_heap_pad().is_none());
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kTest, fs::RootPlan{});
    ::foundation::os::RootSetRef const borrowed = roots.ref();
    CRUCIBLE_TEST_ASSERT(kTest, borrowed.path_of(::foundation::os::slot_of(::foundation::os::HostRoot::tmp)).view()
                                    == ::fixy::TextView{"/tmp"});
    ::foundation::os::PathText<::fixy::kPathBytes> made{};
    {
        fs::TemporaryDirectory const owner =
            std::move(fs::mint_temporary_directory(kTest, roots.ref()).expect("the temporary directory opens"))
                .consume();
        made.append(owner.path().view()).expect("the path of a temporary directory fits a path");
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::starts_with(made.c_text().view(), "/tmp/crucible-"));
        CRUCIBLE_TEST_ASSERT(kTest, is_directory(made.c_text().view()));
    }
    CRUCIBLE_TEST_ASSERT(kTest, !is_directory(made.c_text().view()));
    return 0;
}

// Starts the test again with the one argument kChildMode and no reserved
// argument, and gives whether the child exited with 0.
[[nodiscard]] bool passes_with_no_reserved_argument() noexcept {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kTest, fs::RootPlan{});
    fp::ProgramArguments arguments{};
    arguments.append(kChildMode).expect("the argument of the child fits the list");
    fp::ProgramPath const self = ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(
                                                                    ::fixy::TextView{"/proc/self/exe"}))
                                     .expect("the path of the program is a sanitized path");
    return fp::start_program(kTest, roots.ref(), self, arguments, fp::ProgramEnvironment{})
        .and_then([](fp::ProgramChild child) noexcept {
            return fp::wait_program_within(std::move(child), kChildLimit)
                .map_err([](::foundation::os::Errno error) noexcept {
                    return fp::ProgramStartError{.step = fp::ProgramStartStep::exec, .error = error};
                });
        })
        .is_ok_and([](fp::ChildReport const& report) noexcept { return report.is_exit_with(0); });
}

}  // namespace

int main() {
    os::Args const arguments = os::args();
    check_the_view(arguments);

    if (arguments.size() == 2 && is_argument(arguments, 1, kChildMode)) return run_with_no_reserved_argument();

    if (arguments.size() == 1) {
        check_the_directory_path();
        check_the_heap_pad();
        CRUCIBLE_TEST_ASSERT(kTest, passes_with_no_reserved_argument());
    } else if (arguments.size() == 4) {
        CRUCIBLE_TEST_ASSERT(kTest, is_argument(arguments, 1, "one"));
        CRUCIBLE_TEST_ASSERT(kTest, arguments.get(2).expect("the second argument").size() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, is_argument(arguments, 3, "three four"));
    } else if (arguments.size() == 2) {
        // The two reserved arguments of the command come first in the run of
        // reserved arguments, so each reader gives their values.
        CRUCIBLE_TEST_ASSERT(kTest, is_argument(arguments, 1, "one"));
        CRUCIBLE_TEST_ASSERT(kTest, os::reserved_heap_pad().is_some_and(
                                        [](::fixy::ByteCount pad) noexcept { return pad == ::fixy::ByteCount{64}; }));
        CRUCIBLE_TEST_ASSERT(kTest,
                             os::reserved_temporary_directory().is_some_and([](os::DirectoryPath const& path) noexcept {
                                 return path.c_text().view() == ::fixy::TextView{"/tmp/crucible-reserved"};
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, os::reserved_host_profile_directory().is_none());
    } else {
        // A reserved form before an ordinary argument is an argument too.
        CRUCIBLE_TEST_ASSERT(kTest, arguments.size() == 3);
        CRUCIBLE_TEST_ASSERT(kTest, is_argument(arguments, 1, "--crucible-heap-pad=64"));
        CRUCIBLE_TEST_ASSERT(kTest, is_argument(arguments, 2, "two"));
    }
    CRUCIBLE_TEST_ASSERT(kTest, shows_no_reserved_argument(arguments, arguments.size() == 3 ? 2 : 1));

    ::fixy::check::pass(kTest, "test_os_args: PASSED with {} arguments\n", arguments.size());
    return 0;
}
