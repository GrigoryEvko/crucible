// The end of an IndexRange is the End of its loop, which gives no read and no
// step.  So a read of the end, which would make an index past the range, does
// not compile.

#include <foundation/core/Index.h>

int main() { return static_cast<int>((*foundation::core::IndexRange<3>::end()).raw()); }
