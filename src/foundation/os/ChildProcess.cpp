// The child door of the base (foundation/os/ChildProcess.h).  pipe2, dup3,
// read, write, close, close_range, execve, getrlimit, setrlimit, prctl and
// wait4 go through the raw primitive of foundation/os/Syscall.h, and the exit
// of a child goes through the exit door of that header
// (detail::ChildExitDoor).  The open of the null device beneath the dev root
// of a set goes through the door of the paths of the process
// (foundation/os/ProcessPath.h), and fork goes through the floor of
// src/foundation/os/Intercepted.cpp.  So this file includes no system header.
// The start of a program issues each of its calls with a key or a tag of its
// caller, and each other step with a key of ChildProcessKey.

#include <foundation/os/ChildProcess.h>

#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/PrctlWords.h>
#include <foundation/os/ProcessPath.h>
#include <foundation/os/SchedWords.h>
#include <foundation/os/Syscall.h>

#include "Intercepted.h"

#include <cstddef>
#include <cstdint>

namespace foundation::os::detail {

// The source of the keys of the calls of this file (SyscallKey of
// foundation/os/Syscall.h), and of the exit of a child (ChildExitDoor of the
// same header).  The child door runs below each context, also in a child
// after the fork, so no mint takes its keys from one.  The class is defined
// only in this file, so only this file makes its keys and ends a child.  No
// object of the class exists.
class ChildProcessKey final : ::foundation::NoObject<ChildProcessKey> {
public:
    template <Syscall Call>
    [[nodiscard]] static constexpr SyscallKey<Call> make_() noexcept {
        return SyscallKey<Call>{};
    }

    [[noreturn]] static void exit_(std::uint8_t code) noexcept { ChildExitDoor::exit_(code); }
};

namespace {

// Ends the calling process with code.
[[noreturn]] void exit_process(std::uint8_t code) noexcept { ChildProcessKey::exit_(code); }

// The option WNOHANG of wait4: the call gives zero at once for a child that
// runs.
constexpr std::int32_t kWaitNoHang = 1;

// The parts of a status word of wait4 (wait(2)).  The low 7 bits hold the
// signal that ended the child: zero after an exit, and 0x7f for a stop.  Bit
// 7 tells a core dump.  Bits 8 to 15 hold the exit code, or the signal word
// of a stop.  The kernel writes no other bit.
constexpr std::uint32_t kEndSignalBits = 0x7f;
constexpr std::uint32_t kStopMark = 0x7f;
constexpr std::uint32_t kCoreDumpBit = 0x80;
constexpr std::uint32_t kLowByte = 0xff;
constexpr std::uint32_t kHighByteShift = 8;

// True when the word tells a stop, as WIFSTOPPED of <sys/wait.h> does.
[[nodiscard]] constexpr bool is_stop_word(std::uint32_t word) noexcept { return (word & kLowByte) == kStopMark; }

// Bits 8 to 15 of the word, as WEXITSTATUS and WSTOPSIG of <sys/wait.h> give
// them.
[[nodiscard]] constexpr std::uint8_t high_byte_of(std::uint32_t word) noexcept {
    return static_cast<std::uint8_t>((word >> kHighByteShift) & kLowByte);
}

// The end that the word tells.  A signal from 1 to 0x7e ended the child, as
// WIFSIGNALED of <sys/wait.h> tells, and each other word is an exit with the
// code of bits 8 to 15.
[[nodiscard]] constexpr ChildEnd end_of_word(std::uint32_t word) noexcept {
    std::uint32_t const signal = word & kEndSignalBits;
    if (signal != 0 && signal != kStopMark) {
        return ChildEnd{ChildEndKind::signaled, static_cast<std::uint8_t>(word & kEndSignalBits),
                        (word & kCoreDumpBit) != 0};
    }
    return ChildEnd{ChildEndKind::exited, high_byte_of(word), false};
}

// One wait4 for child with options and no record of use.  The kernel writes
// the status word into status.  The word of the call is the id of the child
// that changed, zero for WNOHANG and a child that runs, or -E for the error
// number E.
[[nodiscard]] long wait_for(std::int32_t child, std::int32_t options, std::int32_t& status) noexcept {
    return raw_syscall(ChildProcessKey::make_<Syscall::wait4>(), child, static_cast<void const*>(&status), options, 0);
}

// The descriptor of the standard error of a process.
constexpr std::int32_t kStandardError = 2;

// The two ends of a pipe, as pipe2 writes them: the read end, then the write
// end.
struct PipeEnds {
    std::int32_t read_end = -1;
    std::int32_t write_end = -1;
};

void close_descriptor(std::int32_t descriptor) noexcept {
    static_cast<void>(raw_syscall(ChildProcessKey::make_<Syscall::close>(), descriptor));
}

// The status of a process holds about 1.5 KB, and the masks of the CPUs grow
// with the count of the CPUs that the kernel can have.  16 KB hold the status
// of a kernel of 8192 CPUs.
constexpr std::size_t kStatusBytes = 16384;

// The bytes of one unit of the lines of /proc/self/status: the kernel writes
// each size in KiB.
constexpr std::uint64_t kStatusUnitBytes = 1024;

// The digits of the line VmSize of the text of /proc/self/status, in KiB:
// the digits after the blanks that follow the key.  Complexity: linear in the
// size of the line.
[[nodiscard]] core::TextView address_space_digits_of(core::TextView line) noexcept {
    std::size_t blanks = 0;
    std::size_t digits = 0;
    for (char const character : line) {
        bool const is_blank = character == ' ' || character == '\t';
        if (digits == 0 && is_blank) {
            ++blanks;
            continue;
        }
        if (character < '0' || character > '9') break;
        ++digits;
    }
    return line.window(blanks, digits).expect("the digits are inside the line");
}

// The size of the address space in the text of /proc/self/status, in bytes.
// A status with no line VmSize, with no digit in it, or with a value that does
// not fit gives none.  Complexity: linear in the size of the status.
[[nodiscard]] core::Option<core::ByteCount> address_space_bytes_of(core::TextView status) noexcept {
    constexpr core::TextView key{"\nVmSize:"};
    return core::find(status, key).and_then([status, key](std::size_t at) noexcept -> core::Option<core::ByteCount> {
        core::TextView const line =
            status.window(at + key.size(), status.size() - at - key.size()).expect("the key is inside the status");
        return core::parse<std::uint64_t>(address_space_digits_of(line))
            .match(
                [](std::uint64_t units) noexcept -> core::Option<core::ByteCount> {
                    return core::checked_mul(units, kStatusUnitBytes).map([](std::uint64_t bytes) noexcept {
                        return core::ByteCount{bytes};
                    });
                },
                [](core::ParseError) noexcept -> core::Option<core::ByteCount> { return core::none; });
    });
}

// Sets the soft limit of the address space to wanted, and at most to the hard
// limit, which the read of the limit gives.
[[nodiscard]] core::Result<core::Unit, Errno> set_soft_limit(core::ByteCount wanted) noexcept {
    KernelLimit limit{};
    CRUCIBLE_TRY(_, unit_of(raw_syscall(ChildProcessKey::make_<Syscall::getrlimit>(), kLimitOfAddressSpace,
                                        static_cast<void const*>(&limit))));
    limit.soft = wanted.raw() < limit.hard ? wanted.raw() : limit.hard;
    return unit_of(raw_syscall(ChildProcessKey::make_<Syscall::setrlimit>(), kLimitOfAddressSpace,
                               static_cast<void const*>(&limit)));
}

// The descriptor of the standard input and of the standard output of a
// process.
constexpr std::int32_t kStandardInput = 0;
constexpr std::int32_t kStandardOutput = 1;

// The first descriptor that a process holds for itself, above the three
// standard ones.
constexpr std::int32_t kFirstOwnDescriptor = 3;

// The last descriptor of a range of close_range: each descriptor up.
constexpr std::uint32_t kLastDescriptor = ~std::uint32_t{0};

// The record that the child of a start of a program writes to the status pipe
// when a step fails: the step and the errno.
struct StatusRecord {
    std::uint32_t step = 0;
    std::uint32_t error = 0;
};

// The descriptors of a start of a program in the parent.
struct ProgramPipes {
    PipeEnds status{};
    PipeEnds output{};
    std::int32_t null_input = -1;
};

// Closes each descriptor of pipes that is open.
void close_program_pipes(ProgramStartKeys const& keys, ProgramPipes const& pipes) noexcept {
    core::FixedArray<std::int32_t, 5> const descriptors{
        pipes.status.read_end, pipes.status.write_end, pipes.output.read_end, pipes.output.write_end, pipes.null_input};
    for (std::int32_t const descriptor : descriptors.view()) {
        if (descriptor >= 0) static_cast<void>(raw_syscall(keys.close, descriptor));
    }
}

// Opens the two pipes of a start of a program, and the null device beneath
// the dev root of roots (the start of a program).  Each descriptor is at 3 or
// above, else the open gives ebadf and keeps no descriptor.
[[nodiscard]] core::Result<ProgramPipes, Errno> open_program_pipes(ProgramStartKeys const& keys,
                                                                   RootSetRef const& roots) noexcept {
    using Opened = core::Result<ProgramPipes, Errno>;
    ProgramPipes pipes{};
    core::Result<OpenNumber, Errno> const opened =
        result_of(raw_syscall(keys.pipe, static_cast<void const*>(&pipes.status), kOpenCloseOnExec))
            .and_then([&keys, &pipes](std::uint64_t) noexcept {
                return result_of(raw_syscall(keys.pipe, static_cast<void const*>(&pipes.output), kOpenCloseOnExec));
            })
            .and_then([&keys, &roots](std::uint64_t) noexcept {
                return open_named(keys.io, keys.block, roots, NamedFile::null_device);
            });
    opened.match([&pipes](OpenNumber number) noexcept { pipes.null_input = number.raw(); }, [](Errno) noexcept {});
    bool const is_standard =
        opened.is_ok()
        && (pipes.status.read_end < kFirstOwnDescriptor || pipes.status.write_end < kFirstOwnDescriptor
            || pipes.output.read_end < kFirstOwnDescriptor || pipes.output.write_end < kFirstOwnDescriptor
            || pipes.null_input < kFirstOwnDescriptor);
    if (opened.is_err() || is_standard) {
        close_program_pipes(keys, pipes);
        // An open that gave each descriptor refuses only a standard one.
        return opened.match([](OpenNumber) noexcept -> Opened { return core::err(Errno::ebadf); },
                            [](Errno error) noexcept -> Opened { return core::err(error); });
    }
    return pipes;
}

// Ends the child of a start of a program after a failed step: the record of
// the step and of the errno of result goes to the status pipe.
[[noreturn]] void fail_program_step(ProgramStartKeys const& keys, std::int32_t status, ProgramStartStep step,
                                    long result) noexcept {
    StatusRecord const record{.step = static_cast<std::uint32_t>(step),
                              .error = core::wrapping_narrow<std::uint32_t>(-result)};
    static_cast<void>(raw_syscall(keys.write, status, static_cast<void const*>(&record), sizeof(record)));
    exit_process(kChildSetupFailed);
}

// Closes each descriptor from 3 up to the soft limit of open files, other
// than keep, with one close for each (the fallback row
// close_descriptor_range).  Complexity: one close for each descriptor below
// the limit.
[[nodiscard]] long close_each_descriptor(ProgramStartKeys const& keys, std::int32_t keep) noexcept {
    KernelLimit limit{};
    long const read_limit = raw_syscall(keys.limit, kLimitOfOpenFiles, static_cast<void const*>(&limit));
    if (read_limit < 0) return read_limit;
    for (std::uint64_t descriptor = kFirstOwnDescriptor; descriptor < limit.soft; ++descriptor) {
        if (descriptor != core::saturating_narrow<std::uint64_t>(keep)) {
            static_cast<void>(raw_syscall(keys.close, descriptor));
        }
    }
    return 0;
}

// Closes each descriptor from 3 up other than keep (the start of a program):
// two calls of close_range around keep, or one close for each descriptor.
[[nodiscard]] long close_own_descriptors(ProgramStartKeys const& keys, std::int32_t keep,
                                         DescriptorClose close) noexcept {
    if (close == DescriptorClose::each_descriptor) return close_each_descriptor(keys, keep);
    long below = 0;
    if (keep > kFirstOwnDescriptor) {
        below = raw_syscall(keys.close_range, kFirstOwnDescriptor, keep - 1, 0);
    }
    long const above = below < 0 ? below : raw_syscall(keys.close_range, keep + 1, kLastDescriptor, 0);
    if (above == -static_cast<long>(Errno::enosys)) return close_each_descriptor(keys, keep);
    return above;
}

// The steps of the child of a start of a program (the start of a program).
// The child ends in the exec or in fail_program_step.
[[noreturn]] void run_program_child(ProgramStartKeys const& keys, ProgramPipes const& pipes, char const* path,
                                    char const* const* arguments, char const* const* environment,
                                    DescriptorClose close) noexcept {
    std::int32_t const status = pipes.status.write_end;
    long moved = raw_syscall(keys.duplicate, pipes.output.write_end, kStandardOutput, 0);
    if (moved >= 0) moved = raw_syscall(keys.duplicate, pipes.output.write_end, kStandardError, 0);
    if (moved >= 0) moved = raw_syscall(keys.duplicate, pipes.null_input, kStandardInput, 0);
    if (moved < 0) fail_program_step(keys, status, ProgramStartStep::standard_descriptors, moved);
    long const closed = close_own_descriptors(keys, status, close);
    if (closed < 0) fail_program_step(keys, status, ProgramStartStep::descriptors, closed);
    long const executed =
        raw_syscall(keys.execute, path, static_cast<void const*>(arguments), static_cast<void const*>(environment));
    fail_program_step(keys, status, ProgramStartStep::exec, executed);
}

// The pointers of the exec of a list of program texts, with first before the
// texts when it is not null, and a null pointer after them.
using ExecPointers = core::FixedArray<char const*, kProgramTexts + 2>;

[[nodiscard]] ExecPointers exec_pointers_of(char const* first,
                                            ProgramTexts const& texts CRUCIBLE_LIFETIMEBOUND) noexcept {
    char const* const base = core::detail::text_first_(texts.bytes());
    core::View<std::uint16_t const> const starts = texts.starts();
    std::size_t const texts_before = first != nullptr ? 1 : 0;
    // The array starts with a null pointer in each place, so the pointer
    // after the last text is null.
    ExecPointers pointers{};
    for (core::Index<kProgramTexts + 2> const place : pointers.indices()) {
        if (place.raw() < texts_before) {
            pointers.set(place, first);
            continue;
        }
        starts.get(place.raw() - texts_before)
            .match([&pointers, place, base](auto start) noexcept { pointers.set(place, base + *start); },
                   [] noexcept {});
    }
    return pointers;
}
void exec_pointers_of(char const* first, ProgramTexts const&& texts) =
    delete("the pointers name the characters of the texts, and a temporary list ends with the full expression");

}  // namespace

core::Result<ProgramStart, ProgramStartError> start_program_(ProgramStartKeys const& keys, RootSetRef const& roots,
                                                             core::CText path, ProgramTexts const& arguments,
                                                             ProgramTexts const& environment,
                                                             DescriptorClose close) noexcept {
    char const* const program = core::detail::c_text_first_(path);
    ExecPointers const argument_pointers = exec_pointers_of(program, arguments);
    ExecPointers const environment_pointers = exec_pointers_of(nullptr, environment);
    DescriptorClose const chosen = mint_flag_admitted<KernelFlag::close_descriptor_range>(running_kernel())
                                       .match(
                                           [close](FlagAdmitted<KernelFlag::close_descriptor_range> range) noexcept {
                                               return close_with_range(close, range);
                                           },
                                           []() noexcept { return DescriptorClose::each_descriptor; });
    core::Result<ProgramPipes, Errno> opened = open_program_pipes(keys, roots);
    if (opened.is_err()) {
        return core::err(ProgramStartError{.step = ProgramStartStep::pipe, .error = opened.err().value_or(Errno::eio)});
    }
    ProgramPipes const pipes = std::move(opened).value_or(ProgramPipes{});
    long const child = fork_process();
    if (child < 0) {
        close_program_pipes(keys, pipes);
        return core::err(ProgramStartError{.step = ProgramStartStep::fork, .error = error_of_word(child)});
    }
    if (child == 0) {
        run_program_child(keys, pipes, program, first_of_(core::detail::BaseLayerRead{}, argument_pointers.view()),
                          first_of_(core::detail::BaseLayerRead{}, environment_pointers.view()), chosen);
    }
    static_cast<void>(raw_syscall(keys.close, pipes.status.write_end));
    static_cast<void>(raw_syscall(keys.close, pipes.output.write_end));
    static_cast<void>(raw_syscall(keys.close, pipes.null_input));
    StatusRecord record{};
    core::Result<std::uint64_t, Errno> const taken = result_of_restarted([&keys, &pipes, &record]() noexcept {
        return raw_syscall(keys.read, pipes.status.read_end, static_cast<void const*>(&record), sizeof(record));
    });
    static_cast<void>(raw_syscall(keys.close, pipes.status.read_end));
    if (taken.is_ok_and([](std::uint64_t count) noexcept { return count == 0; })) {
        return ProgramStart{core::wrapping_narrow<std::int32_t>(child), pipes.output.read_end};
    }
    // The child wrote its record in one write of 8 bytes to an empty pipe,
    // so the read gives the whole record, and no other result can come.  The
    // read end is a blocking pipe of this call, and the record is a local
    // object, so the read gives no error other than eintr, which
    // result_of_restarted takes.  An error as a value would leave a child that
    // can run its program with no wait, so the door ends the process.
    if (!taken.is_ok_and([](std::uint64_t count) noexcept { return count == sizeof(StatusRecord); })) {
        core::fatal("the read of the status pipe of the start of a program gave no whole record");
    }
    static_cast<void>(wait_child_(core::wrapping_narrow<std::int32_t>(child)).is_ok());
    static_cast<void>(raw_syscall(keys.close, pipes.output.read_end));
    return core::err(ProgramStartError{.step = static_cast<ProgramStartStep>(record.step),
                                       .error = error_of_code(core::wrapping_narrow<int>(record.error))});
}

core::Result<ChildStart, Errno> start_child_() noexcept {
    PipeEnds ends{};
    long const opened =
        raw_syscall(ChildProcessKey::make_<Syscall::pipe2>(), static_cast<void const*>(&ends), kOpenCloseOnExec);
    if (opened < 0) {
        return core::err(error_of_word(opened));
    }
    long const child = fork_process();
    if (child < 0) {
        close_descriptor(ends.read_end);
        close_descriptor(ends.write_end);
        return core::err(error_of_word(child));
    }
    if (child == 0) {
        // dup3 with no flag clears O_CLOEXEC on the copy, so the standard
        // error of the child stays open.
        long const moved = raw_syscall(ChildProcessKey::make_<Syscall::dup3>(), ends.write_end, kStandardError, 0);
        close_descriptor(ends.read_end);
        close_descriptor(ends.write_end);
        // Core dump of foundation/os/ChildProcess.h.
        long const undumped = raw_syscall(ChildProcessKey::make_<Syscall::prctl>(), kPrctlSetDumpable, kNotDumpable);
        if (moved < 0 || undumped < 0) {
            exit_process(kChildSetupFailed);
        }
        return ChildStart{0, -1};
    }
    close_descriptor(ends.write_end);
    return ChildStart{static_cast<std::int32_t>(child), ends.read_end};
}

void make_child_dumpable_() noexcept {
    if (raw_syscall(ChildProcessKey::make_<Syscall::prctl>(), kPrctlSetDumpable, kDumpable) < 0) {
        exit_process(kChildSetupFailed);
    }
}

// The kernel writes at most the size of the request, and prefix_up_to holds
// that bound with one compare.
core::Result<core::View<char>, Errno> read_child_output_(std::int32_t error_output, core::View<char> bytes) noexcept {
    char* const first = first_of_(core::detail::BaseLayerRead{}, bytes);
    std::size_t const count = bytes.size();
    CRUCIBLE_TRY(taken, result_of_restarted([error_output, first, count]() noexcept {
                     return raw_syscall(ChildProcessKey::make_<Syscall::read>(), error_output, first, count);
                 }));
    return bytes.prefix_up_to(static_cast<std::size_t>(taken));
}

void close_child_output_(std::int32_t error_output) noexcept { close_descriptor(error_output); }

// A wait with no option reports no stop of a child that the caller does not
// trace, and no continue.  So each word of the wait of a child with no tracer
// tells an exit or a signal.
core::Result<ChildEnd, Errno> wait_child_(std::int32_t child) noexcept {
    std::int32_t status = 0;
    CRUCIBLE_TRY(_, result_of_restarted([child, &status]() noexcept { return wait_for(child, 0, status); }));
    return end_of_word(core::bit_cast<std::uint32_t>(status));
}

core::Result<ChildEvent, Errno> wait_child_event_(std::int32_t child, ChildWait mode) noexcept {
    std::int32_t const options = mode == ChildWait::poll ? kWaitNoHang : 0;
    std::int32_t status = 0;
    CRUCIBLE_TRY(changed, result_of_restarted(
                              [child, options, &status]() noexcept { return wait_for(child, options, status); }));
    if (changed == 0) {
        return ChildEvent{};
    }
    std::uint32_t const word = core::bit_cast<std::uint32_t>(status);
    if (is_stop_word(word)) {
        return ChildEvent{ChildChange::stopped, ChildEnd{}, high_byte_of(word)};
    }
    return ChildEvent{ChildChange::ended, end_of_word(word), 0};
}

void exit_child_(std::uint8_t code) noexcept { exit_process(code); }

// The child runs the limit before its exec, and the child holds no context.
// The gate CtxFitsChildProcess of fixy/os/Process.h checks the context of the
// parent.  So the read goes through the floor with no tag.
core::Result<core::Unit, Errno> limit_address_space_(core::ByteCount margin) noexcept {
    using Limited = core::Result<core::Unit, Errno>;
    core::FixedText<kStatusBytes> status{};
    return read_file_floor_("/proc/self/status", status).and_then([&status, margin](core::Unit) noexcept -> Limited {
        return address_space_bytes_of(status.view())
            .match(
                [margin](core::ByteCount size) noexcept -> Limited {
                    return set_soft_limit(core::ByteCount{core::saturating_add(size.raw(), margin.raw())});
                },
                []() noexcept -> Limited { return core::err(Errno::einval); });
    });
}

}  // namespace foundation::os::detail

namespace foundation::os {

ChildEnd decode_child_end(std::int32_t status_word) noexcept {
    return detail::end_of_word(core::bit_cast<std::uint32_t>(status_word));
}

}  // namespace foundation::os
