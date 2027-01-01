// The read of the mark of a thread (fixy/os/ThreadMark.h): the pin event and the count.

#include <fixy/os/ThreadMark.h>

#include <fixy/os/CpuPinned.h>

namespace fixy::thread {

ThreadMark read_thread_mark() noexcept {
    return ThreadMark{.pin_event = ::fixy::detail::tls_pin_event, .changes = detail::tls_thread_changes};
}

}  // namespace fixy::thread
