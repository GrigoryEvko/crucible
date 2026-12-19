// Tests of the lines of a file of fixy/os/FileLines.h.
//
// The lines of /proc/self/status come in order with no long line.  The one
// line of /proc/self/cmdline, which ends with no newline, is the whole file.
// The lines of /proc/cpuinfo through a capacity of 64 characters split into
// the short lines, which come, and the long lines, which the door counts, and
// the two make the lines of a read with a large capacity.  A stop ends the
// read, and a missing file gives the open step.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/FileLines.h>
#include <foundation/core/Algorithms.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>

#include <cstddef>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The capacity of a line that holds each line of the files of the test.
constexpr std::size_t kWideLine = 16384;

// The count of the lines that a read gave and the count of the long lines
// that the door counted.
struct LineCounts {
    std::size_t lines = 0;
    std::size_t long_lines = 0;
};

// The lines of /proc/self/status come in order, the first is the name of the
// process, and no line passes the capacity.
void test_reads_each_line_of_a_file() {
    std::size_t lines = 0;
    bool is_name_first = false;
    auto count = [&lines, &is_name_first](::fixy::TextView line) noexcept {
        if (lines == 0) is_name_first = ::foundation::core::starts_with(line, ::fixy::TextView{"Name:"});
        ++lines;
        return ::foundation::os::Visit::proceed;
    };
    auto const read =
        ::fixy::os::for_each_file_line<kWideLine>(kTest.cap().io, kTest.cap().block, "/proc/self/status", count);
    CRUCIBLE_TEST_ASSERT(kTest, read.is_ok_and([](::fixy::os::FileLinesRead const& done) {
        return done.end == ::fixy::os::LinesEnd::read_all && done.long_lines.raw() == 0;
    }));
    CRUCIBLE_TEST_ASSERT(kTest, lines > 4 && is_name_first);
    ::fixy::check::pass(kTest, "the lines of a file come in order with no long line\n");
}

// /proc/self/cmdline ends with no newline, so it is one line, and the line is
// the whole file.
void test_gives_a_last_line_with_no_newline() {
    ::fixy::FixedText<4096> whole{};
    CRUCIBLE_TEST_ASSERT(
        kTest, ::foundation::os::read_file(kTest.cap().io, kTest.cap().block, "/proc/self/cmdline", whole).is_ok());
    std::size_t lines = 0;
    bool is_whole = false;
    auto compare = [&lines, &is_whole, &whole](::fixy::TextView line) noexcept {
        is_whole = line == whole.view();
        ++lines;
        return ::foundation::os::Visit::proceed;
    };
    auto const read =
        ::fixy::os::for_each_file_line<kWideLine>(kTest.cap().io, kTest.cap().block, "/proc/self/cmdline", compare);
    CRUCIBLE_TEST_ASSERT(kTest, read.is_ok() && lines == 1 && is_whole);
    ::fixy::check::pass(kTest, "a last line with no newline is a line\n");
}

// The counts of the lines of /proc/cpuinfo through Capacity: the lines that
// came, each at most Capacity characters, and the long lines of the door.
template <std::size_t Capacity>
[[nodiscard]] LineCounts count_cpuinfo_lines() noexcept {
    LineCounts counts{};
    std::size_t over_capacity = 0;
    auto count = [&counts, &over_capacity](::fixy::TextView line) noexcept {
        ++counts.lines;
        if (line.size() > Capacity) ++over_capacity;
        return ::foundation::os::Visit::proceed;
    };
    auto const read =
        ::fixy::os::for_each_file_line<Capacity>(kTest.cap().io, kTest.cap().block, "/proc/cpuinfo", count);
    bool const is_read = read.is_ok_and([&counts](::fixy::os::FileLinesRead const& done) {
        counts.long_lines = done.long_lines.raw();
        return done.end == ::fixy::os::LinesEnd::read_all;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_read && over_capacity == 0);
    return counts;
}

// A capacity of 64 characters gives the short lines of /proc/cpuinfo and
// counts its long lines, such as the line of the flags of each CPU.  The two
// make the lines of a read with a capacity that holds each line.
void test_counts_the_long_lines() {
    LineCounts const wide = count_cpuinfo_lines<kWideLine>();
    LineCounts const narrow = count_cpuinfo_lines<64>();
    CRUCIBLE_TEST_ASSERT(kTest, wide.long_lines == 0 && narrow.long_lines > 0);
    CRUCIBLE_TEST_ASSERT(kTest, narrow.lines + narrow.long_lines == wide.lines);
    ::fixy::check::pass(kTest, "a capacity of 64 gives the short lines and counts the long lines\n");
}

// A visitor that answers stop gets no more lines.
void test_stops_at_a_stop() {
    std::size_t lines = 0;
    auto stop = [&lines](::fixy::TextView) noexcept {
        ++lines;
        return ::foundation::os::Visit::stop;
    };
    auto const read =
        ::fixy::os::for_each_file_line<kWideLine>(kTest.cap().io, kTest.cap().block, "/proc/self/status", stop);
    CRUCIBLE_TEST_ASSERT(kTest, read.is_ok_and([](::fixy::os::FileLinesRead const& done) {
        return done.end == ::fixy::os::LinesEnd::stopped;
    }));
    CRUCIBLE_TEST_ASSERT(kTest, lines == 1);
    ::fixy::check::pass(kTest, "a stop ends the read of the lines\n");
}

// The open of a missing file gives the open step with enoent.
void test_gives_the_error_of_the_open() {
    auto ignore = [](::fixy::TextView) noexcept { return ::foundation::os::Visit::proceed; };
    auto const read =
        ::fixy::os::for_each_file_line<kWideLine>(kTest.cap().io, kTest.cap().block, "/proc/self/no-such-file", ignore);
    CRUCIBLE_TEST_ASSERT(kTest, read.is_err_and([](::fixy::os::FileLinesError const& error) {
        return error
            == ::fixy::os::FileLinesError{.step = ::fixy::os::FileLinesStep::open,
                                          .error = ::foundation::os::Errno::enoent};
    }));
    ::fixy::check::pass(kTest, "a missing file gives the open step\n");
}

}  // namespace

int main() {
    test_reads_each_line_of_a_file();
    test_gives_a_last_line_with_no_newline();
    test_counts_the_long_lines();
    test_stops_at_a_stop();
    test_gives_the_error_of_the_open();
    return 0;
}
