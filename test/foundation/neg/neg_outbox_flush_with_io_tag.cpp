// The flush of the outbox takes the allocation capability and no other tag,
// so the IO tag of a context does not pass.

#include <foundation/alloc/Outbox.h>
#include <foundation/effects/Effect.h>

int main() {
    ::foundation::alloc::OutboxFlushed const proof =
        ::foundation::alloc::flush_thread_outbox(::foundation::effects::testing::test().io);
    static_cast<void>(proof);
    return 0;
}
