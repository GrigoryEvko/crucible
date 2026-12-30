// The child door of fixy/os/Process.h: a child that exits with a code, a
// child whose body returns, a child that aborts, a child that is not
// dumpable, a child whose output is larger than the report and than a pipe,
// a child that limits its address space, a Child that no wait takes, and the
// decode of a wait.
// The report holds the end of the child and the last bytes of its standard
// error.
//
// The wait with a limit: a child that ends before the limit, and a child
// that blocks on its full pipe and ends at the limit with a report.  The
// child at the limit writes lines that hold their own index, so the test
// reads the count of its output from the output, and not from the size of a
// pipe or from the time that the child got.  The limit of the child with no
// tracer starts after the child sleeps on its full pipe, and the tracer of a
// traced child sums the results of its writes, so the two cases also refuse
// a report that lost the output.
//
// The traced child: the stops of its system calls, a text in its memory, a
// signal that ends it, its limit, and a TracedChild that no wait takes.
//
// The copy of an owner in a child of a fork: the copy of a Child takes no
// output of the parent, and the copy of a TracedChild sends no signal.
//
// The probe of a process: the process of the test, a child before and after
// its wait, an id that no process can hold, two ids that the kernel refuses,
// and the answer of each error.
//
// The identity door: the effective user id against the status of the process.

#include "../scratch_dir.h"
#include "child_probe.h"
#include "copy_fork.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Abort.h>
#include <foundation/os/ChildProcess.h>
#include <foundation/os/File.h>
#include <foundation/os/PageSource.h>
#include <foundation/Quarantine.h>

#include <cstdint>
#include <utility>

namespace {

namespace fp = ::fixy::process;
using child_probe::dumpable_flag_of_this_process;
using child_probe::kGetpidNumber;
using child_probe::kOpenat2Number;
using child_probe::kOpenatNumber;
using child_probe::kWriteNumber;
using crucible::test::CopyFork;

// The text of each line of the large output.
constexpr ::fixy::TextView kLongLine{
    "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"};

// The count of the lines of the large output.  With the last line of four
// characters, the output has about 40,000 bytes: more than the report holds.
// The child with no wait writes two times as many, more than a pipe of 64 KiB
// holds.
constexpr int kLongLines = 400;

// The first index of a counted line.  Each index from it to the last index of
// write_counted_lines has eight digits, so each counted line has the same
// length.
constexpr std::uint32_t kFirstLineIndex = 10000000;

// A counted line: kLongLine, a space, the eight digits of its index and a
// newline.  The report of a text of at most 512 bytes is one write, and the
// kernel puts a write of at most PIPE_BUF bytes into a pipe whole or not at
// all.  So a pipe holds only whole counted lines.
constexpr std::size_t kIndexDigits = 8;
constexpr std::size_t kCountedLineBytes = kLongLine.size() + 1 + kIndexDigits + 1;

// The count of the counted lines of a child: more than 2 MiB, which is more
// than the largest pipe that the kernel makes, 16 pages of 64 KiB.  So the
// child blocks on its full pipe, at each size of a pipe.
constexpr std::uint32_t kCountedLines = (std::uint32_t{2} << 20) / kCountedLineBytes + 1;

// The limit of a wait whose child never ends by itself, and the limit of a
// wait whose child ends at once.
constexpr fp::WaitLimit kShortLimit{200};
constexpr fp::WaitLimit kLongLimit{60000};

// The path that the traced child reads, and the capacity of a text that holds
// each path of an open: the bound of the kernel, PATH_MAX.
constexpr ::foundation::os::AbsoluteCText kStatusPath{"/proc/self/status"};
constexpr std::size_t kPathCapacity = 4096;

// The largest count of the bytes of /proc/self/status that the test reads.
constexpr std::size_t kStatusBytes = 65536;

// An id above PID_MAX_LIMIT of a 64-bit kernel, 4194304, so no process can
// hold it.  And the smallest id that the kernel reads as a negative word.
constexpr fp::ProcessId kIdAboveTheLimit{4194305};
constexpr fp::ProcessId kNegativeId{0x80000000U};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[limit-of-the-host]: the test sets a limit of the address space through the C library, to find a host that ignores it, such as qemu-user")
#include <sys/resource.h>

namespace {

// Sets the soft limit of the address space of the calling process to zero
// through setrlimit of the C library, and keeps the hard limit.  Each map
// after it fails on a host that honors the limit.  The probe takes no door
// of the base, so a defect of the door of the limit does not read as a host
// that ignores the limit.
[[nodiscard]] bool limit_address_space_to_zero() noexcept {
    ::rlimit limit{};
    if (::getrlimit(RLIMIT_AS, &limit) != 0) return false;
    limit.rlim_cur = 0;
    return ::setrlimit(RLIMIT_AS, &limit) == 0;
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

template <class Body>
[[nodiscard]] fp::ChildReport run_child(::fixy::TestRunnerCtx const& test, Body&& body) {
    fp::Child child = fp::spawn_child(test, std::forward<Body>(body)).expect("the test starts a child");
    return fp::wait(std::move(child)).expect("the test waits for its child");
}

// True when a wait found no child of the calling process.
[[nodiscard]] bool is_refused_with_echild(::fixy::Result<fp::ChildReport, ::foundation::os::Errno> const& waited) {
    return waited.is_err_and(
        [](::foundation::os::Errno error) noexcept { return error == ::foundation::os::Errno::echild; });
}

// Starts a traced child, or gives none on a host that refuses the trace, such
// as the emulator of a cross build.  The skip writes a line.
template <class Body>
[[nodiscard]] ::fixy::Option<fp::TracedChild> start_traced(::fixy::TestRunnerCtx const& test, fp::TracedMemory memory,
                                                           Body&& body) {
    ::fixy::Result<fp::TracedChild, ::foundation::os::Errno> started =
        fp::spawn_traced_child(test, memory, std::forward<Body>(body));
    if (started.is_err() && started.err().value_or(::foundation::os::Errno::eio) == ::foundation::os::Errno::eperm) {
        ::fixy::check::pass(test, "  [skipped] the host refuses the trace of a child\n");
        return ::fixy::none;
    }
    return ::fixy::Option<fp::TracedChild>::some(std::move(started).expect("the test starts a traced child"));
}

// Writes the large output to the standard error two times, which is more
// than a pipe of 64 KiB holds.
void write_more_than_a_pipe() noexcept {
    for (int line = 0; line < 2 * kLongLines; ++line) {
        ::fixy::report(::fixy::Sink::Err, "{}\n", kLongLine);
    }
}

// Writes kCountedLines counted lines to the standard error.  The line k, from
// 1, holds the index kFirstLineIndex + k.  Complexity: one write for each line.
void write_counted_lines() noexcept {
    for (std::uint32_t line = 1; line <= kCountedLines; ++line) {
        ::fixy::report(::fixy::Sink::Err, "{} {}\n", kLongLine, kFirstLineIndex + line);
    }
}

// The count of the bytes that a child of write_counted_lines wrote, from the
// last line of its output: the index of that line less kFirstLineIndex, times
// kCountedLineBytes.  An empty output gives zero.  An output that does not end
// with a counted line gives no value.
[[nodiscard]] ::fixy::Option<std::uint64_t> counted_bytes_of(::fixy::TextView output) noexcept {
    if (output.size() == 0) return ::fixy::Option<std::uint64_t>::some(std::uint64_t{0});
    if (output.size() < kCountedLineBytes || !::fixy::ends_with(output, ::fixy::TextView{"\n"})) return ::fixy::none;
    ::fixy::TextView const last =
        output.window(output.size() - kCountedLineBytes, kCountedLineBytes).value_or(::fixy::TextView{});
    if (!::fixy::starts_with(last, kLongLine)) return ::fixy::none;
    ::fixy::TextView const digits = last.window(kLongLine.size() + 1, kIndexDigits).value_or(::fixy::TextView{});
    return ::fixy::parse<std::uint32_t>(digits).ok().match(
        [](std::uint32_t index) noexcept -> ::fixy::Option<std::uint64_t> {
            if (index <= kFirstLineIndex) return ::fixy::none;
            return ::fixy::Option<std::uint64_t>::some(std::uint64_t{index - kFirstLineIndex} * kCountedLineBytes);
        },
        []() noexcept -> ::fixy::Option<std::uint64_t> { return ::fixy::none; });
}

// The count of a planted output: zero for no line, the bytes of the lines for
// whole counted lines, and no value for an output that does not end with a
// counted line.
void counted_bytes_read_the_last_line(::fixy::TestRunnerCtx const& test) {
    ::fixy::FixedText<4 * kCountedLineBytes> lines{};
    CRUCIBLE_TEST_ASSERT(test, counted_bytes_of(lines.view()).value_or(std::uint64_t{1}) == 0);
    ::fixy::FixedArray<::fixy::TextView, 2> const indices{::fixy::TextView{"10000001"}, ::fixy::TextView{"10000002"}};
    for (::fixy::TextView const index : indices) {
        lines.append(kLongLine).expect("a counted line fits the text");
        lines.append(' ').expect("a counted line fits the text");
        lines.append(index).expect("a counted line fits the text");
        lines.append('\n').expect("a counted line fits the text");
    }
    CRUCIBLE_TEST_ASSERT(test, counted_bytes_of(lines.view()).value_or(std::uint64_t{0}) == 2 * kCountedLineBytes);
    ::fixy::TextView const cut = lines.view().window(0, lines.view().size() - 1).value_or(::fixy::TextView{});
    CRUCIBLE_TEST_ASSERT(test, counted_bytes_of(cut).is_none());
    ::fixy::TextView const tail = lines.view().window(1, lines.view().size() - 1).value_or(::fixy::TextView{});
    CRUCIBLE_TEST_ASSERT(test, counted_bytes_of(tail).value_or(std::uint64_t{0}) == 2 * kCountedLineBytes);
    CRUCIBLE_TEST_ASSERT(test, counted_bytes_of(::fixy::TextView{"x 10000001\n"}).is_none());
}

// The report of a child of write_counted_lines that the limit ended.  The wait
// read no byte while the child ran, so the pipe held each line that the child
// wrote, and the report holds the last bytes of them.  The count of those
// bytes is a fact of the run: a new pipe holds 64 KiB, or less than 16 KiB
// when the user holds more pipe pages than pipe-user-pages-soft, and the child
// writes only as many lines as the CPU time that it gets before the limit.  So
// the count comes from the last line of the output, which the child wrote.
// The check gives that count.
std::uint64_t check_counted_report(::fixy::TestRunnerCtx const& test, fp::ChildReport const& report) {
    CRUCIBLE_TEST_ASSERT(test, report.is_ended_at_limit());
    CRUCIBLE_TEST_ASSERT(test, report.is_signaled_by(fp::kLimitSignal));
    ::fixy::Option<std::uint64_t> const counted = counted_bytes_of(report.output());
    if (counted.is_none()) {
        ::fixy::report(::fixy::Sink::Err, "the report of {} bytes does not end with a counted line:\n{}\n",
                       report.output().size(), report.output());
    }
    CRUCIBLE_TEST_ASSERT(test, counted.is_some());
    std::uint64_t const written =
        counted.match([](std::uint64_t bytes) noexcept { return bytes; }, []() noexcept { return std::uint64_t{0}; });
    std::uint64_t const kept = written < fp::kChildOutputCapacity ? written : fp::kChildOutputCapacity;
    CRUCIBLE_TEST_ASSERT(test, report.output().size() == kept);
    CRUCIBLE_TEST_ASSERT(test, report.dropped_bytes() == written - kept);
    return written;
}

// The state letter of a process in /proc/PID/stat: the letter after the
// parenthesis that ends the name of its command.  A failed read gives 'X', the
// letter of a process that is gone.  Complexity: linear in the bytes of the
// file.
[[nodiscard]] char process_state_of(fp::ProcessId process) noexcept {
    ::foundation::os::AbsolutePathText<::fixy::kPathBytes> path{"/proc/"};
    path.append_decimal(std::to_underlying(process)).expect("the path of the process fits a path");
    path.append(::fixy::TextView{"/stat"}).expect("the path of the process fits a path");
    ::fixy::FixedText<kPathCapacity> stat{};
    ::foundation::effects::Test const test = ::foundation::effects::testing::test();
    if (::foundation::os::read_file(test.io, test.block, path.c_text(), stat).is_err()) return 'X';
    // The letter is the second character after a ')', and the last ')' wins.
    char state = 'X';
    std::size_t since_parenthesis = 0;
    for (char const character : stat.view()) {
        ++since_parenthesis;
        if (character == ')') since_parenthesis = 0;
        if (since_parenthesis == 2) state = character;
    }
    return state;
}

// Waits until a child of write_counted_lines sleeps (S), which it does only in
// the write that waits for room in its full pipe, or until it ends.  The wait
// reads the state of the child again and again, and reads no clock.
void wait_until_the_pipe_is_full(fp::ProcessId process) noexcept {
    for (;;) {
        char const state = process_state_of(process);
        if (state == 'S' || state == 'Z' || state == 'X') return;
    }
}

void child_exits_with_its_code(::fixy::TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(test, [&test] noexcept {
        ::fixy::report(::fixy::Sink::Err, "the child writes this line\n");
        fp::exit_now(test, 3);
    });
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(3));
    CRUCIBLE_TEST_ASSERT(test, !report.is_signaled_by(::foundation::os::kAbortSignal));
    CRUCIBLE_TEST_ASSERT(test, report.output() == ::fixy::TextView{"the child writes this line\n"});
    CRUCIBLE_TEST_ASSERT(test, report.dropped_bytes() == 0);
    CRUCIBLE_TEST_ASSERT(test, !report.is_ended_at_limit());
}

void child_body_returns(::fixy::TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(test, [] noexcept {});
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(test, report.output().size() == 0);
}

void child_aborts(::fixy::TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(test, [] noexcept { ::fixy::fatal("the child ends here"); });
    CRUCIBLE_TEST_ASSERT(test, report.is_signaled_by(::foundation::os::kAbortSignal));
    CRUCIBLE_TEST_ASSERT(test, ::fixy::find(report.output(), ::fixy::TextView{"the child ends here"}).is_some());
    // The core dump of foundation/os/ChildProcess.h: the kernel writes no
    // core dump of a child of the door, also with no core limit.
    CRUCIBLE_TEST_ASSERT(test, !report.end().has_core_dump);
}

// A child of the door is not dumpable, so no host writes a core dump of it
// (the core dump of foundation/os/ChildProcess.h).  The child exits with the
// dumpable flag that the kernel gives it.
void child_is_not_dumpable(::fixy::TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(
        test, [&test] noexcept { fp::exit_now(test, static_cast<std::uint8_t>(dumpable_flag_of_this_process())); });
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
}

void child_writes_more_than_the_report(::fixy::TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(test, [] noexcept {
        for (int line = 0; line < kLongLines; ++line) {
            ::fixy::report(::fixy::Sink::Err, "{}\n", kLongLine);
        }
        ::fixy::report(::fixy::Sink::Err, "END\n");
    });
    constexpr std::uint64_t total = std::uint64_t{kLongLines} * (kLongLine.size() + 1) + 4;
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(test, report.output().size() == fp::kChildOutputCapacity);
    CRUCIBLE_TEST_ASSERT(test, report.dropped_bytes() == total - fp::kChildOutputCapacity);
    CRUCIBLE_TEST_ASSERT(test, ::fixy::ends_with(report.output(), ::fixy::TextView{"x\nEND\n"}));
}

// The address-space limit of fixy/os/Process.h.  A child limits its address
// space to its size and kLimitMargin more.  Then a reserve of four times the
// margin fails with enomem and maps nothing, and a reserve of a small range
// still succeeds.  The parent keeps its own limit, so its reserve of the same
// size succeeds after the child.  Each reserve maps no page with access, and
// each range that the test ends is small.
//
// The case first probes the host.  qemu-user takes a limit of the address
// space of its guest with no error and ignores it, because the limit would
// also hold for qemu.  On such a host the case writes its skip line, as the
// traced cases do on a host that refuses the trace.
constexpr std::size_t kLimitMargin = std::size_t{64} << 20;
constexpr std::size_t kSmallReserve = std::size_t{4} << 20;

// The exit code of the probe child on a host that ignores the limit.
constexpr std::uint8_t kLimitIgnored = 3;

// True when the host ignores a limit of the address space.  A child sets its
// limit to zero through the C library, and a reserve of a small range then
// fails on a host that honors the limit.
[[nodiscard]] bool host_ignores_the_limit(::fixy::TestRunnerCtx const& test) {
    fp::ChildReport const report = run_child(test, [&test] noexcept {
        CRUCIBLE_TEST_ASSERT(test, limit_address_space_to_zero());
        if (::foundation::os::reserve(::fixy::ByteCount{kSmallReserve}, ::foundation::os::ReserveAlignment::page)
                .is_ok()) {
            fp::exit_now(test, kLimitIgnored);
        }
    });
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0) || report.is_exit_with(kLimitIgnored));
    return report.is_exit_with(kLimitIgnored);
}

void child_limits_its_address_space(::fixy::TestRunnerCtx const& test) {
    namespace os = ::foundation::os;
    if (host_ignores_the_limit(test)) {
        ::fixy::check::pass(test, "  [skipped] the host ignores a limit of the address space\n");
        return;
    }
    fp::ChildReport const report = run_child(test, [&test](fp::ForkedChild const& child) noexcept {
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, child, ::fixy::ByteCount{kLimitMargin}).is_ok());
        auto const refused = os::reserve(::fixy::ByteCount{4 * kLimitMargin}, os::ReserveAlignment::page);
        CRUCIBLE_TEST_ASSERT(
            test, refused.err().is_some_and([](os::Errno error) noexcept { return error == os::Errno::enomem; }));
        CRUCIBLE_TEST_ASSERT(test, os::reserve(::fixy::ByteCount{kSmallReserve}, os::ReserveAlignment::page).is_ok());
    });
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(test, report.output().size() == 0);
    CRUCIBLE_TEST_ASSERT(test, os::reserve(::fixy::ByteCount{4 * kLimitMargin}, os::ReserveAlignment::page).is_ok());
}

// The destructor of a Child that no wait took reads its output and waits for
// it, so a child that writes more than a pipe holds does not block the test.
void child_with_no_wait(::fixy::TestRunnerCtx const& test) {
    fp::Child child =
        fp::spawn_child(test, [] noexcept { write_more_than_a_pipe(); }).expect("the test starts a child");
    CRUCIBLE_TEST_ASSERT(test, static_cast<std::uint32_t>(child.id()) > 0);
}

// The decode of a status word of waitpid gives the end of a wait.  On Linux,
// the bits 8 to 15 of the word hold the exit code, the low seven bits hold
// the signal, and the bit 0x80 tells that the kernel wrote a core dump.  No
// child of the door writes a core dump, so only the decode of a word shows
// the bit.
void decode_tells_the_core_dump(::fixy::TestRunnerCtx const& test) {
    namespace os = ::foundation::os;
    os::ChildEnd const exited = os::decode_child_end(0x0300);
    CRUCIBLE_TEST_ASSERT(test, exited.kind == os::ChildEndKind::exited);
    CRUCIBLE_TEST_ASSERT(test, exited.number == 3);
    CRUCIBLE_TEST_ASSERT(test, !exited.has_core_dump);

    os::ChildEnd const aborted = os::decode_child_end(0x0006);
    CRUCIBLE_TEST_ASSERT(test, aborted.kind == os::ChildEndKind::signaled);
    CRUCIBLE_TEST_ASSERT(test, aborted.number == os::kAbortSignal);
    CRUCIBLE_TEST_ASSERT(test, !aborted.has_core_dump);

    os::ChildEnd const dumped = os::decode_child_end(0x0086);
    CRUCIBLE_TEST_ASSERT(test, dumped.kind == os::ChildEndKind::signaled);
    CRUCIBLE_TEST_ASSERT(test, dumped.number == os::kAbortSignal);
    CRUCIBLE_TEST_ASSERT(test, dumped.has_core_dump);

    // The signal 11 is SIGSEGV.
    os::ChildEnd const faulted = os::decode_child_end(0x008b);
    CRUCIBLE_TEST_ASSERT(test, faulted.kind == os::ChildEndKind::signaled);
    CRUCIBLE_TEST_ASSERT(test, faulted.number == 11);
    CRUCIBLE_TEST_ASSERT(test, faulted.has_core_dump);
}

// A child that ends before the limit gives its own end, and its output.
void child_ends_within_the_limit(::fixy::TestRunnerCtx const& test) {
    fp::Child child = fp::spawn_child(test, [&test] noexcept {
                          ::fixy::report(::fixy::Sink::Err, "the child ends in time\n");
                          fp::exit_now(test, 4);
                      }).expect("the test starts a child");
    fp::ChildReport const report = fp::wait_within(std::move(child), kLongLimit).expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(4));
    CRUCIBLE_TEST_ASSERT(test, !report.is_ended_at_limit());
    CRUCIBLE_TEST_ASSERT(test, report.output() == ::fixy::TextView{"the child ends in time\n"});
}

// The wait with a limit reads no output while the child runs, so a child that
// writes more than a pipe holds blocks on the full pipe.  The wait ends it at
// the limit, and then the report holds the last bytes of the pipe.
// The limit starts after the child sleeps on its full pipe, so the report
// holds at least one line.
void child_on_a_full_pipe_ends_at_the_limit(::fixy::TestRunnerCtx const& test) {
    fp::Child child = fp::spawn_child(test, [] noexcept { write_counted_lines(); }).expect("the test starts a child");
    wait_until_the_pipe_is_full(child.id());
    fp::ChildReport const report =
        fp::wait_within(std::move(child), kShortLimit).expect("the test waits for its child");
    std::uint64_t const written = check_counted_report(test, report);
    CRUCIBLE_TEST_ASSERT(test, written >= kCountedLineBytes);
}

// The visitor of a trace sees the entry of getpid and its exit, whose word is
// the id of the child.
void traced_child_stops_at_its_system_calls(::fixy::TestRunnerCtx const& test) {
    ::fixy::Option<fp::TracedChild> started = start_traced(test, fp::TracedMemory::sealed, [&test] noexcept {
        static_cast<void>(fp::current_process(test));
        fp::exit_now(test, 5);
    });
    if (started.is_none()) return;
    fp::TracedChild child = std::move(started).expect("the host traces the child");
    std::uint32_t const id = static_cast<std::uint32_t>(child.id());
    bool is_in_getpid = false;
    bool has_seen_the_id = false;
    fp::ChildReport const report =
        fp::trace_within(std::move(child), kLongLimit, [&](fp::SyscallStop const& stop) noexcept {
            stop.match([&is_in_getpid](
                           fp::SyscallEntry const& entry) noexcept { is_in_getpid = entry.number() == kGetpidNumber; },
                       [&is_in_getpid, &has_seen_the_id, id](fp::SyscallExit const& exit) noexcept {
                           if (!is_in_getpid) return;
                           has_seen_the_id = has_seen_the_id || exit.result() == std::int64_t{id};
                           is_in_getpid = false;
                       });
            CRUCIBLE_TEST_ASSERT(test, static_cast<std::uint32_t>(stop.child()) == id);
        }).expect("the test traces its child");
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(5));
    CRUCIBLE_TEST_ASSERT(test, !report.is_ended_at_limit());
    CRUCIBLE_TEST_ASSERT(test, has_seen_the_id);
}

// A visit that gives Visit::stop ends the child at that stop.  The child of the
// case exits with 5 behind its getpid, and it never gets there.
void traced_child_ends_at_a_stop_of_its_visit(::fixy::TestRunnerCtx const& test) {
    ::fixy::Option<fp::TracedChild> started = start_traced(test, fp::TracedMemory::sealed, [&test] noexcept {
        static_cast<void>(fp::current_process(test));
        fp::exit_now(test, 5);
    });
    if (started.is_none()) return;
    int exits_of_getpid = 0;
    bool is_in_getpid = false;
    fp::ChildReport const report =
        fp::trace_within(std::move(started).expect("the host traces the child"), kLongLimit,
                         [&](fp::SyscallStop const& stop) noexcept {
                             return stop.match(
                                 [&is_in_getpid](fp::SyscallEntry const& entry) noexcept {
                                     is_in_getpid = entry.number() == kGetpidNumber;
                                     return is_in_getpid ? ::foundation::os::Visit::stop
                                                         : ::foundation::os::Visit::proceed;
                                 },
                                 [&is_in_getpid, &exits_of_getpid](fp::SyscallExit const&) noexcept {
                                     if (is_in_getpid) ++exits_of_getpid;
                                     return ::foundation::os::Visit::proceed;
                                 });
                         })
            .expect("the test traces its child");
    CRUCIBLE_TEST_ASSERT(test, report.is_signaled_by(fp::kLimitSignal) && report.is_ended_at_limit());
    CRUCIBLE_TEST_ASSERT(test, is_in_getpid && exits_of_getpid == 0);
}

// The reads of the path of each open of a traced child: the count that gave
// the path of the child, and the count that the kernel refused with eio.
struct PathReads {
    int found = 0;
    int refused = 0;
};

// Traces a child that opens kStatusPath, and reads the path of each openat or
// openat2 from the memory of the child.  None on a host that refuses the trace.
[[nodiscard]] ::fixy::Option<PathReads> read_the_paths_of_a_child(::fixy::TestRunnerCtx const& test,
                                                                  fp::TracedMemory memory) {
    ::fixy::Option<fp::TracedChild> started = start_traced(test, memory, [] noexcept {
        ::fixy::FixedText<4096> status{};
        ::foundation::effects::Test const child = ::foundation::effects::testing::test();
        static_cast<void>(::foundation::os::read_file(child.io, child.block, kStatusPath, status));
    });
    if (started.is_none()) return ::fixy::none;
    PathReads reads{};
    fp::ChildReport const report =
        fp::trace_within(
            std::move(started).expect("the host traces the child"), kLongLimit,
            [&reads](fp::SyscallStop const& stop) noexcept {
                stop.match(
                    [&reads, &stop](fp::SyscallEntry const& entry) noexcept {
                        bool const is_open = entry.number() == kOpenatNumber || entry.number() == kOpenat2Number;
                        if (!is_open) return;
                        ::fixy::FixedText<kPathCapacity> path{};
                        fp::ChildAddress const address{entry.argument(fp::SyscallArgument::second)};
                        ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> const read =
                            stop.read_text(address, path);
                        if (read.is_ok() && path.view() == kStatusPath.view()) ++reads.found;
                        if (read.is_err()
                            && read.err().value_or(::foundation::os::Errno::eio) == ::foundation::os::Errno::eio) {
                            ++reads.refused;
                        }
                    },
                    [](fp::SyscallExit const&) noexcept {});
            })
            .expect("the test traces its child");
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    return ::fixy::Option<PathReads>::some(reads);
}

// The visitor reads the path of an open from the memory of a readable
// child.  The kernel refuses the same read in a sealed child, which is not
// dumpable.
void traced_child_gives_a_text_of_its_memory(::fixy::TestRunnerCtx const& test) {
    ::fixy::Option<PathReads> readable = read_the_paths_of_a_child(test, fp::TracedMemory::readable);
    if (readable.is_none()) return;
    PathReads const from_readable = std::move(readable).expect("the host traces the child");
    CRUCIBLE_TEST_ASSERT(test, from_readable.found >= 1);
    CRUCIBLE_TEST_ASSERT(test, from_readable.refused == 0);
    PathReads const from_sealed =
        read_the_paths_of_a_child(test, fp::TracedMemory::sealed).expect("the host traces the child");
    CRUCIBLE_TEST_ASSERT(test, from_sealed.found == 0);
    CRUCIBLE_TEST_ASSERT(test, from_sealed.refused >= 1);
}

// The tracer delivers the signal of the child, so the abort ends the child
// by SIGABRT, as it ends a child with no tracer.
void traced_child_ends_by_its_signal(::fixy::TestRunnerCtx const& test) {
    ::fixy::Option<fp::TracedChild> started =
        start_traced(test, fp::TracedMemory::sealed, [] noexcept { ::foundation::os::abort_process(); });
    if (started.is_none()) return;
    fp::ChildReport const report = fp::wait_within(std::move(started).expect("the host traces the child"), kLongLimit)
                                       .expect("the test waits for its traced child");
    CRUCIBLE_TEST_ASSERT(test, report.is_signaled_by(::foundation::os::kAbortSignal));
    CRUCIBLE_TEST_ASSERT(test, !report.is_ended_at_limit());
}

// A traced child that blocks on its full pipe ends at the limit of its wait.
void traced_child_ends_at_the_limit(::fixy::TestRunnerCtx const& test) {
    ::fixy::Option<fp::TracedChild> started =
        start_traced(test, fp::TracedMemory::sealed, [] noexcept { write_counted_lines(); });
    if (started.is_none()) return;
    fp::ChildReport const report = fp::wait_within(std::move(started).expect("the host traces the child"), kShortLimit)
                                       .expect("the test waits for its traced child");
    static_cast<void>(check_counted_report(test, report));
}

// The report of a traced child at the limit holds each byte that the writes of
// the child put into its pipe.  The visitor sums the result of each write at
// its exit stop: a count that the kernel gives the tracer, and not a byte of
// the pipe.  A write can end in the kernel after the last stop that the
// visitor saw, so the pipe can hold one line more than the sum.
void traced_child_report_holds_each_write(::fixy::TestRunnerCtx const& test) {
    ::fixy::Option<fp::TracedChild> started =
        start_traced(test, fp::TracedMemory::sealed, [] noexcept { write_counted_lines(); });
    if (started.is_none()) return;
    bool is_in_write = false;
    std::uint64_t written_at_exits = 0;
    fp::ChildReport const report =
        fp::trace_within(std::move(started).expect("the host traces the child"), kShortLimit,
                         [&is_in_write, &written_at_exits](fp::SyscallStop const& stop) noexcept {
                             stop.match(
                                 [&is_in_write](fp::SyscallEntry const& entry) noexcept {
                                     is_in_write = entry.number() == kWriteNumber;
                                 },
                                 [&is_in_write, &written_at_exits](fp::SyscallExit const& exit) noexcept {
                                     if (is_in_write && exit.result() > 0) {
                                         written_at_exits += static_cast<std::uint64_t>(exit.result());
                                     }
                                     is_in_write = false;
                                 });
                         })
            .expect("the test traces its child");
    std::uint64_t const written = check_counted_report(test, report);
    CRUCIBLE_TEST_ASSERT(test, written == written_at_exits || written == written_at_exits + kCountedLineBytes);
}

// The destructor of a TracedChild that no wait took ends the child, so the
// child, which waits in its first stop, does not stay.
void traced_child_with_no_wait(::fixy::TestRunnerCtx const& test) {
    ::fixy::Option<fp::TracedChild> started = start_traced(test, fp::TracedMemory::sealed, [] noexcept {});
    if (started.is_none()) return;
    fp::TracedChild const child = std::move(started).expect("the host traces the child");
    CRUCIBLE_TEST_ASSERT(test, static_cast<std::uint32_t>(child.id()) > 0);
}

// A copy of a Child in a child of a fork reads no byte of the output and waits
// for no process (the copy of an owner).  The first fork ends its copy, and the
// second one waits for it and gets echild.  The Child of the test then gives
// its whole output.  An end that read the output of the parent reads it to its
// end, so the report of the test would hold no byte.
void copy_of_a_child_leaves_the_output(::fixy::TestRunnerCtx const& test) {
    fp::Child child = fp::spawn_child(test, [] noexcept {
                          ::fixy::report(::fixy::Sink::Err, "the output of the child\n");
                      }).expect("the test starts a child");
    CopyFork const ending = CopyFork::here();
    if (ending.is_child()) {
        static_cast<void>(fp::Child{std::move(child)});
        return CopyFork::end_child<void>();
    }
    CRUCIBLE_TEST_ASSERT(test, ending.has_child_ended_well());
    CopyFork const waiting = CopyFork::here();
    if (waiting.is_child()) {
        CRUCIBLE_TEST_ASSERT(test, is_refused_with_echild(fp::wait(std::move(child))));
        return CopyFork::end_child<void>();
    }
    CRUCIBLE_TEST_ASSERT(test, waiting.has_child_ended_well());
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(test, report.output() == ::fixy::TextView{"the output of the child\n"});
}

// A copy of a TracedChild in a child of a fork sends no signal.  The first fork
// ends its copy, and the second one waits for it and gets echild.  The traced
// child then runs from its first stop to its own end.
void copy_of_a_traced_child_sends_no_signal(::fixy::TestRunnerCtx const& test) {
    ::fixy::Option<fp::TracedChild> started = start_traced(test, fp::TracedMemory::sealed, [] noexcept {});
    if (started.is_none()) return;
    fp::TracedChild child = std::move(started).expect("the host traces the child");
    CopyFork const ending = CopyFork::here();
    if (ending.is_child()) {
        static_cast<void>(fp::TracedChild{std::move(child)});
        return CopyFork::end_child<void>();
    }
    CRUCIBLE_TEST_ASSERT(test, ending.has_child_ended_well());
    CopyFork const waiting = CopyFork::here();
    if (waiting.is_child()) {
        CRUCIBLE_TEST_ASSERT(test, is_refused_with_echild(fp::wait_within(std::move(child), kLongLimit)));
        return CopyFork::end_child<void>();
    }
    CRUCIBLE_TEST_ASSERT(test, waiting.has_child_ended_well());
    fp::ChildReport const report =
        fp::wait_within(std::move(child), kLongLimit).expect("the test waits for its traced child");
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
}

// The process probe of fixy/os/Process.h.  A child that ended holds its id
// until its wait, so it is alive.  After the wait the kernel frees the id, and
// it gives the ids in a sequence up to 4194304, so no other process takes the
// id before the next probe.
void probe_tells_the_state_of_a_process(::fixy::TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, fp::probe_process(test, fp::current_process(test)) == fp::ProcessState::alive);
    fp::Child child = fp::spawn_child(test, [] noexcept {}).expect("the test starts a child");
    fp::ProcessId const child_id = child.id();
    CRUCIBLE_TEST_ASSERT(test, fp::probe_process(test, child_id) == fp::ProcessState::alive);
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(test, fp::probe_process(test, child_id) == fp::ProcessState::gone);
    CRUCIBLE_TEST_ASSERT(test, fp::probe_process(test, kIdAboveTheLimit) == fp::ProcessState::gone);
    // The kernel gives einval for the id zero and for a negative word.
    CRUCIBLE_TEST_ASSERT(test, fp::probe_process(test, fp::ProcessId{}) == fp::ProcessState::unknown);
    CRUCIBLE_TEST_ASSERT(test, fp::probe_process(test, kNegativeId) == fp::ProcessState::unknown);
}

// An open that the kernel refuses for a process that it holds is alive, and
// each error other than esrch and eperm is unknown.
void probe_judges_each_error(::fixy::TestRunnerCtx const& test) {
    using ::foundation::os::Errno;
    CRUCIBLE_TEST_ASSERT(test, fp::detail::judge_probe_error_(Errno::esrch) == fp::ProcessState::gone);
    CRUCIBLE_TEST_ASSERT(test, fp::detail::judge_probe_error_(Errno::eperm) == fp::ProcessState::alive);
    CRUCIBLE_TEST_ASSERT(test, fp::detail::judge_probe_error_(Errno::einval) == fp::ProcessState::unknown);
    CRUCIBLE_TEST_ASSERT(test, fp::detail::judge_probe_error_(Errno::enoent) == fp::ProcessState::unknown);
    CRUCIBLE_TEST_ASSERT(test, fp::detail::judge_probe_error_(Errno::emfile) == fp::ProcessState::unknown);
}

// The effective user id of the line Uid of /proc/PID/status, or no value.
// The line holds the real, the effective, the saved and the file system user
// ids, each after a tab.  The open of a directory follows no symbolic link, so
// the path names the process by its id and not by the link /proc/self.
[[nodiscard]] ::fixy::Option<std::uint32_t> status_effective_user(::fixy::TestRunnerCtx const& test) {
    ::foundation::os::AbsolutePathText<::fixy::kPathBytes> path{"/proc/"};
    path.append_decimal(std::to_underlying(fp::current_process(test))).expect("the path of the process fits a path");
    ::fixy::fs::ReadRootHandle const self =
        ::crucible::test::open_planned_root<::fixy::fs::read_root_rights>(
            test,
            ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(path.c_text().view()))
                .expect("the path of the process passes the sanitizer"))
            .expect("the directory of the process opens");
    ::fixy::GrowText status = ::fixy::mint_grow_text(kStatusBytes);
    if (::fixy::fs::read_whole_at(test, ::foundation::effects::testing::test().alloc, self.ref(), "status", status)
            .is_err()) {
        return ::fixy::none;
    }
    return status.with_view([](::fixy::TextView text) -> ::fixy::Option<std::uint32_t> {
        constexpr ::fixy::TextView kUidLine{"\nUid:\t"};
        std::size_t const line = ::fixy::find(text, kUidLine).value_or(text.size());
        if (line == text.size()) return ::fixy::none;
        ::fixy::TextView const fields =
            text.window(line + kUidLine.size(), text.size() - line - kUidLine.size()).value_or(::fixy::TextView{});
        std::size_t const real_end = ::fixy::find(fields, '\t').value_or(fields.size());
        if (real_end == fields.size()) return ::fixy::none;
        ::fixy::TextView const rest =
            fields.window(real_end + 1, fields.size() - real_end - 1).value_or(::fixy::TextView{});
        std::size_t const effective_end = ::fixy::find(rest, '\t').value_or(rest.size());
        return ::fixy::parse<std::uint32_t>(rest.window(0, effective_end).value_or(::fixy::TextView{})).ok();
    });
}

// The identity door of fixy/os/Process.h: the effective user id of the door is
// the effective user id of the status of the process in /proc.
void current_user_is_the_effective_user(::fixy::TestRunnerCtx const& test) {
    ::fixy::Option<std::uint32_t> oracle = status_effective_user(test);
    CRUCIBLE_TEST_ASSERT(test, oracle.is_some());
    CRUCIBLE_TEST_ASSERT(test, std::to_underlying(fp::current_user(test)) == std::move(oracle).value_or(0xFFFFFFFFU));
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    child_exits_with_its_code(test);
    child_body_returns(test);
    child_aborts(test);
    child_is_not_dumpable(test);
    child_writes_more_than_the_report(test);
    child_limits_its_address_space(test);
    child_with_no_wait(test);
    decode_tells_the_core_dump(test);
    child_ends_within_the_limit(test);
    counted_bytes_read_the_last_line(test);
    child_on_a_full_pipe_ends_at_the_limit(test);
    traced_child_stops_at_its_system_calls(test);
    traced_child_ends_at_a_stop_of_its_visit(test);
    traced_child_gives_a_text_of_its_memory(test);
    traced_child_ends_by_its_signal(test);
    traced_child_ends_at_the_limit(test);
    traced_child_report_holds_each_write(test);
    traced_child_with_no_wait(test);
    copy_of_a_child_leaves_the_output(test);
    copy_of_a_traced_child_sends_no_signal(test);
    probe_tells_the_state_of_a_process(test);
    probe_judges_each_error(test);
    current_user_is_the_effective_user(test);
    ::fixy::check::pass(test, "test_child_process: PASSED\n");
    return 0;
}
