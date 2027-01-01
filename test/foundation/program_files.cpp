// The files of program_files.h.

#include "program_files.h"

#include <foundation/Quarantine.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[opens-program-files]: the test needs a message queue and another standard error, and no door of the base opens them")
#include <errno.h>
#include <fcntl.h>
#include <mqueue.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <string>

namespace test_program_files {

namespace {

// Asks for a notice that sends no signal.
bool ask_for_notice(QueueNumber queue) noexcept {
    ::sigevent event{};
    event.sigev_notify = SIGEV_NONE;
    return ::mq_notify(static_cast<::mqd_t>(queue), &event) == 0;
}

}  // namespace

fixy::Option<QueueNumber> open_queue_with_notice() noexcept {
    std::string const name = "/crucible-program-files-" + std::to_string(::getpid());
    ::mqd_t const number = ::mq_open(name.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600, nullptr);
    if (number < 0) return fixy::none;
    static_cast<void>(::mq_unlink(name.c_str()));
    QueueNumber const queue{number};
    if (!ask_for_notice(queue)) return fixy::none;
    return fixy::some(queue);
}

bool has_notice(QueueNumber queue) noexcept { return !ask_for_notice(queue) && errno == EBUSY; }

void close_queue(QueueNumber queue) noexcept { static_cast<void>(::mq_close(static_cast<::mqd_t>(queue))); }

bool takes_a_write(std::int32_t number) noexcept {
    int const flags = ::fcntl(number, F_GETFL);
    return flags >= 0 && (flags & O_ACCMODE) != O_RDONLY;
}

fixy::Option<HeldStream> take_standard_error(StreamKind kind) noexcept {
    int ends[2] = {-1, -1};
    bool const is_open = kind == StreamKind::pipe ? ::pipe2(ends, O_CLOEXEC) == 0
                                                  : ::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) == 0;
    if (!is_open) return fixy::none;
    int const before = ::fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3);
    bool const is_placed = before >= 0 && ::dup2(ends[1], STDERR_FILENO) == STDERR_FILENO;
    static_cast<void>(::close(ends[1]));
    if (!is_placed) {
        static_cast<void>(::close(ends[0]));
        if (before >= 0) static_cast<void>(::close(before));
        return fixy::none;
    }
    return fixy::some(HeldStream{.read_end = ends[0], .standard_error = before});
}

fixy::FixedText<kReportBytes> finish_reports(HeldStream stream) noexcept {
    // The last write end closes here, so the read finds the end of the stream.
    static_cast<void>(::dup2(stream.standard_error, STDERR_FILENO));
    static_cast<void>(::close(stream.standard_error));
    fixy::FixedText<kReportBytes> text{};
    for (char byte = 0; ::read(stream.read_end, &byte, 1) == 1;)
        if (text.append(byte).is_err()) break;
    static_cast<void>(::close(stream.read_end));
    return text;
}

}  // namespace test_program_files
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
