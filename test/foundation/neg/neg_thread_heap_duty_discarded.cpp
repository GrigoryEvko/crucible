// A duty that the caller discards leaves the heap of the thread with no end,
// so a begin whose duty no local keeps does not compile.

#include <foundation/alloc/Root.h>

int main() {
    ::foundation::alloc::begin_thread_heap();
    return 0;
}
