#pragma once

// Files of a program beside a thread with a table of descriptors of its own (foundation/os/EventFiles.h).
//
//   open_queue_with_notice()   a POSIX message queue whose process asked the kernel for a notice of the next message
//   has_notice(queue)          true while that request stands
//   close_queue(queue)         closes the queue
//   takes_a_write(number)      true when the number names a file of the calling thread that is open for writes
//   read_reports_of(kind, work)
//                              runs work while the standard error of the process is a stream of the kind, and gives the
//                              text that came through it
//
// The kernel ends the request for a notice at each close of a descriptor of the queue by a thread of the process, also at
// the close of a copy in another table of descriptors.  So the request tells if a thread closed a copy of a file of the
// program.

#include <fixy/Core.h>

#include <cstdint>

namespace test_program_files {

// The descriptor of a queue with no name.
enum class QueueNumber : std::int32_t {
};

// Opens a queue and asks for a notice, or gives none on a host with no message queues.
[[nodiscard]] fixy::Option<QueueNumber> open_queue_with_notice() noexcept;

// True while the request stands, because the kernel refuses a second one then.  The call makes a new one after its end.
[[nodiscard]] bool has_notice(QueueNumber queue) noexcept;

void close_queue(QueueNumber queue) noexcept;

[[nodiscard]] bool takes_a_write(std::int32_t number) noexcept;

// What the standard error of the process is during a test.  An open of /proc/self/fd/2 works for a pipe and not for a
// socket.
enum class StreamKind : std::uint8_t {
    pipe,
    socket,
};

// The bytes that one call of read_reports_of can give.  A pipe and a socket hold more, so no write of work waits.
inline constexpr std::size_t kReportBytes = 256;

// Puts one end of a fresh stream in the place of the standard error.  finish_reports puts the first one back.
struct HeldStream {
    std::int32_t read_end = -1;
    std::int32_t standard_error = -1;
};
[[nodiscard]] fixy::Option<HeldStream> take_standard_error(StreamKind kind) noexcept;
[[nodiscard]] fixy::FixedText<kReportBytes> finish_reports(HeldStream stream) noexcept;

// Work starts the thread that reports and waits for its end.  None when the host gives no stream.
template <class Work>
[[nodiscard]] fixy::Option<fixy::FixedText<kReportBytes>> read_reports_of(StreamKind kind, Work const& work) noexcept {
    return take_standard_error(kind).map([&work](HeldStream stream) noexcept {
        work();
        return finish_reports(stream);
    });
}

}  // namespace test_program_files
