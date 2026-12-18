// A flush of the outbox gives blocks back to other heaps, so it takes the
// allocation capability, and a flush with no tag does not compile.

#include <foundation/alloc/Outbox.h>

int main() {
    ::foundation::alloc::OutboxFlushed const proof = ::foundation::alloc::flush_thread_outbox();
    static_cast<void>(proof);
    return 0;
}
