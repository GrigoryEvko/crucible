// A proof of a flush holds for the call that made it only, so a copy that
// outlives the call does not compile.

#include <foundation/alloc/Outbox.h>
#include <foundation/effects/Effect.h>

int main() {
    ::foundation::alloc::OutboxFlushed const proof =
        ::foundation::alloc::flush_thread_outbox(::foundation::effects::testing::test().alloc);
    ::foundation::alloc::OutboxFlushed const kept = proof;
    static_cast<void>(kept);
    return 0;
}
