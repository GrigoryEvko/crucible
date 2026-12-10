// The child door of the base (foundation/os/ChildProcess.h).  pipe2, dup3,
// read, close, getrlimit and setrlimit go through the raw primitive of
// foundation/os/Syscall.h, and fork, waitpid and _exit go through the floor of
// src/foundation/os/Intercepted.cpp.  So this file includes no system header.

#include <foundation/os/ChildProcess.h>

#include <foundation/NoObject.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/SchedWords.h>
#include <foundation/os/Syscall.h>

#include "Intercepted.h"

#include <cstddef>
#include <cstdint>

namespace foundation::os::detail {

// The source of the keys of the calls of this file (SyscallKey of
// foundation/os/Syscall.h).  The child door runs below each context, also in
// a child after the fork, so no mint takes its keys from one.  The class is
// defined only in this file, so only this file makes its keys.  No object of
// the class exists.
class ChildProcessKey final : ::foundation::NoObject<ChildProcessKey> {
public:
    template <Syscall Call>
    [[nodiscard]] static constexpr SyscallKey<Call> make_() noexcept {
        return SyscallKey<Call>{};
    }
};

namespace {

// The descriptor of the standard error of a process.
constexpr std::int32_t kStandardError = 2;

// The option of prctl that sets the dumpable flag of the process
// (PR_SET_DUMPABLE), the value of the flag that refuses each core dump, and
// the value of the default flag.  <linux/prctl.h> gives them, and no door
// owns that header.  The test of the child door reads the flag in a child,
// and a traced child reads its memory only when it is dumpable, so a wrong
// value fails the test.
constexpr int kSetDumpable = 4;
constexpr int kNotDumpable = 0;
constexpr int kDumpable = 1;

// The two ends of a pipe, as pipe2 writes them: the read end, then the write
// end.
struct PipeEnds {
    std::int32_t read_end = -1;
    std::int32_t write_end = -1;
};

void close_descriptor(std::int32_t descriptor) noexcept {
    static_cast<void>(raw_syscall(ChildProcessKey::make_<Syscall::close>(), descriptor));
}

[[nodiscard]] ChildEnd child_end_of(ProcessStatus const& status) noexcept {
    ChildEndKind const kind = status.end == ProcessEnd::signaled ? ChildEndKind::signaled : ChildEndKind::exited;
    return ChildEnd{kind, status.number, status.has_core_dump};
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
    long const read_limit = raw_syscall(ChildProcessKey::make_<Syscall::getrlimit>(), kLimitOfAddressSpace,
                                        static_cast<void const*>(&limit));
    if (read_limit < 0) {
        return core::err(static_cast<Errno>(-read_limit));
    }
    limit.soft = wanted.raw() < limit.hard ? wanted.raw() : limit.hard;
    long const set_limit = raw_syscall(ChildProcessKey::make_<Syscall::setrlimit>(), kLimitOfAddressSpace,
                                       static_cast<void const*>(&limit));
    if (set_limit < 0) {
        return core::err(static_cast<Errno>(-set_limit));
    }
    return core::Unit{};
}

}  // namespace

core::Result<ChildStart, Errno> start_child_() noexcept {
    PipeEnds ends{};
    long const opened =
        raw_syscall(ChildProcessKey::make_<Syscall::pipe2>(), static_cast<void const*>(&ends), kOpenCloseOnExec);
    if (opened < 0) {
        return core::err(static_cast<Errno>(-opened));
    }
    long const child = fork_process();
    if (child < 0) {
        close_descriptor(ends.read_end);
        close_descriptor(ends.write_end);
        return core::err(static_cast<Errno>(-child));
    }
    if (child == 0) {
        // dup3 with no flag clears O_CLOEXEC on the copy, so the standard
        // error of the child stays open.
        long const moved = raw_syscall(ChildProcessKey::make_<Syscall::dup3>(), ends.write_end, kStandardError, 0);
        close_descriptor(ends.read_end);
        close_descriptor(ends.write_end);
        // Core dump of foundation/os/ChildProcess.h.
        long const undumped = raw_syscall(ChildProcessKey::make_<Syscall::prctl>(), kSetDumpable, kNotDumpable);
        if (moved < 0 || undumped < 0) {
            exit_process(kChildSetupFailed);
        }
        return ChildStart{0, -1};
    }
    close_descriptor(ends.write_end);
    return ChildStart{static_cast<std::int32_t>(child), ends.read_end};
}

void make_child_dumpable_() noexcept {
    if (raw_syscall(ChildProcessKey::make_<Syscall::prctl>(), kSetDumpable, kDumpable) < 0) {
        exit_process(kChildSetupFailed);
    }
}

// The kernel writes at most the size of the request, and prefix_up_to holds
// that bound with one compare.
core::Result<core::View<char>, Errno> read_child_output_(std::int32_t error_output, core::View<char> bytes) noexcept {
    char* const first = first_of_(core::detail::BaseLayerRead{}, bytes);
    long taken = raw_syscall(ChildProcessKey::make_<Syscall::read>(), error_output, first, bytes.size());
    while (taken == -static_cast<long>(Errno::eintr)) {
        taken = raw_syscall(ChildProcessKey::make_<Syscall::read>(), error_output, first, bytes.size());
    }
    if (taken < 0) {
        return core::err(static_cast<Errno>(-taken));
    }
    return bytes.prefix_up_to(static_cast<std::size_t>(taken));
}

void close_child_output_(std::int32_t error_output) noexcept { close_descriptor(error_output); }

core::Result<ChildEnd, Errno> wait_child_(std::int32_t child) noexcept {
    ProcessStatus status{};
    long waited = wait_process(child, status);
    while (waited == -static_cast<long>(Errno::eintr)) {
        waited = wait_process(child, status);
    }
    if (waited < 0) {
        return core::err(static_cast<Errno>(-waited));
    }
    return child_end_of(status);
}

core::Result<ChildEvent, Errno> wait_child_event_(std::int32_t child, ChildWait mode) noexcept {
    ProcessWait const wait = mode == ChildWait::poll ? ProcessWait::poll : ProcessWait::block;
    ProcessEvent event{};
    long waited = wait_process_event(child, wait, event);
    while (waited == -static_cast<long>(Errno::eintr)) {
        waited = wait_process_event(child, wait, event);
    }
    if (waited < 0) {
        return core::err(static_cast<Errno>(-waited));
    }
    if (event.change == ProcessChange::ended) {
        return ChildEvent{ChildChange::ended, child_end_of(event.end), 0};
    }
    if (event.change == ProcessChange::stopped) {
        return ChildEvent{ChildChange::stopped, ChildEnd{}, event.stop_signal};
    }
    return ChildEvent{};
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
    return detail::child_end_of(detail::decode_process_status(status_word));
}

}  // namespace foundation::os
