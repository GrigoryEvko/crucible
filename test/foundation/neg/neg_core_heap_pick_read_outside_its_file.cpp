// The build gives its pick of the allocator to src/foundation/os/Heap.cpp
// alone.  A unit that reads the constant after foundation/core/Heap.h could
// have another form than the library, with no message, so the header poisons
// the name and the unit does not compile.

#include <foundation/core/Heap.h>

int main() {
#if defined(CRUCIBLE_HEAP_ON_HEARTH)
    return 1;
#else
    return 0;
#endif
}
