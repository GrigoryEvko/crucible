// The sink write of the Report family, which foundation/core/Report.h
// declares: the one write of the base to standard output or standard error,
// for report(), fatal(), unreachable() and the contract handler.
//
// The write issues the raw primitive directly.  A report can come from a
// signal handler, or while its thread holds the lock of the heap or of a
// stdio stream, and the primitive takes no lock and allocates nothing.  A
// failed write of a process that ends next has no caller to tell, so the
// write gives no Result.  In a build with ThreadSanitizer, the primitive gives
// the write to write(2) of the C library, so a write that blocks on a full
// pipe still runs the handler of a signal.  test_contract_handler shows this
// under the tsan preset.
//
// Each write holds a block of SIGPIPE (the pipe signal of
// foundation/os/PipeSignal.h).  So a stream with no reader gives epipe and no
// signal, and the write stops.  A report must not end the process by a signal
// that the caller did not choose.  A fatal exit writes through the sink, and
// a report can come from a library in a host process, such as the vessel in
// Python.  The text of a report to a stream with no reader is lost, and the
// process continues.  test_report_sink_pipe shows a report to each stream and
// a fatal exit.

#include <foundation/core/Report.h>

#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PipeSignal.h>
#include <foundation/os/ProcessPath.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os::detail {

// The source of the keys of the report sink (SyscallKey of
// foundation/os/Syscall.h).  A report runs below each context, also in the
// fatal exit, so no mint takes its keys from one.  The class is defined only
// in this file, so only this file makes its keys.  No object of the class
// exists.
class ReportSinkKey final : ::foundation::NoObject<ReportSinkKey> {
public:
    template <Syscall Call>
    [[nodiscard]] static constexpr SyscallKey<Call> make_() noexcept {
        return SyscallKey<Call>{};
    }

    // The key of the open of a stream of the process (foundation/os/ProcessPath.h).
    [[nodiscard]] static constexpr ProcessPathKey path_key_() noexcept { return ProcessPathKey{}; }
};

}  // namespace foundation::os::detail

namespace foundation::core::detail {

namespace {

// The descriptors of standard output and standard error.
constexpr int kStandardOutput = 1;
constexpr int kStandardError = 2;

// Opens the stream of the process for a thread whose own table of descriptors
// has none (foundation/os/EventFiles.h).  The first thread has the table of the
// program.  No value when the process closed the stream.  Where the host refuses
// the copy of a descriptor, the text for a socket is lost too (files of another
// table of foundation/os/ProcessPath.h).
[[nodiscard]] Option<os::OpenNumber> open_stream_of_process(Sink sink) noexcept {
    int const number = sink == Sink::Out ? kStandardOutput : kStandardError;
    return os::detail::open_file_of_table_(os::detail::ReportSinkKey::path_key_(), os::detail::TableOfThread::first,
                                           wrapping_narrow<std::uint32_t>(number))
        .ok();
}

}  // namespace

void write_sink_(Sink sink, char const* bytes, std::size_t count) noexcept {
    // A value outside the two enumerators writes to standard error.  The
    // write must not end the process, because the fatal exit writes through
    // it.
    int descriptor = sink == Sink::Out ? kStandardOutput : kStandardError;
    bool has_opened = false;
    os::PipeSignalBlock block = os::PipeSignalBlock::block_calling_thread();
    // write(2) can take fewer bytes than it was given, and a signal can end
    // it early, so the loop writes again.  A descriptor that refuses the
    // bytes ends the write.  Epipe is the refusal of a pipe or a socket with
    // no reader, and the block then takes the SIGPIPE of the write.
    std::size_t written = 0;
    bool has_stopped = false;
    while (!has_stopped && written < count) {
        os::result_of(os::raw_syscall(os::detail::ReportSinkKey::make_<os::Syscall::write>(), descriptor,
                                      bytes + written, count - written))
            .match(
                [&](std::uint64_t taken) {
                    written += static_cast<std::size_t>(taken);
                    has_stopped = taken == 0;
                },
                [&](os::Errno error) {
                    has_stopped = error != os::Errno::eintr;
                    if (error == os::Errno::epipe) {
                        block.mark_broken_pipe();
                    }
                    if (error == os::Errno::ebadf && !has_opened) {
                        for (os::OpenNumber const stream : open_stream_of_process(sink)) {
                            descriptor = stream.raw();
                            has_opened = true;
                            has_stopped = false;
                        }
                    }
                });
    }
    if (has_opened)
        static_cast<void>(os::raw_syscall(os::detail::ReportSinkKey::make_<os::Syscall::close>(), descriptor));
}

}  // namespace foundation::core::detail
