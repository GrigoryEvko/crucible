// The build gives the inline door to each unit that links the library
// foundation.  Only foundation/core/Storage.h reads the constant, one time.  The
// header then poisons the name, so a unit that reads it does not compile and
// cannot pick a form of its own.

#include <foundation/core/Storage.h>

int main() {
#if defined(CRUCIBLE_HEAP_DOOR_INLINE)
    return 1;
#else
    return 0;
#endif
}
