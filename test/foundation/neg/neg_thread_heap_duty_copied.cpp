// A thread has one duty to end its heap, so a copy of the duty, which a
// second end could consume, does not compile.

#include <foundation/alloc/Root.h>

int main() {
    ::foundation::alloc::ThreadHeapDuty duty = ::foundation::alloc::begin_thread_heap();
    ::foundation::alloc::ThreadHeapDuty second = duty;
    static_cast<::foundation::alloc::ThreadHeapDuty&&>(second).end();
    static_cast<::foundation::alloc::ThreadHeapDuty&&>(duty).end();
    return 0;
}
