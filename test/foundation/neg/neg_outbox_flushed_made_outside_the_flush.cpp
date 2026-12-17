// Only flush_thread_outbox makes an OutboxFlushed, so a proof of a flush with
// no flush does not compile.

#include <foundation/alloc/Outbox.h>

int main() {
    ::foundation::alloc::OutboxFlushed const proof{};
    static_cast<void>(proof);
    return 0;
}
