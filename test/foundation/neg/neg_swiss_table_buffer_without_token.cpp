// A table that takes its storage with no allocation token.  The storage of a table
// comes from the place that its token names, so each allocation shows at its call.
// A call with the capacity alone finds no function.

#include <foundation/SwissTableBuffer.h>

int main() {
    auto table = ::foundation::SwissTableBuffer<const int*>::allocate(16);
    return table.capacity() == 16 ? 0 : 1;
}
