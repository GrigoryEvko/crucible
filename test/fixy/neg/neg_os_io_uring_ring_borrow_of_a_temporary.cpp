// The borrow of a ring that ends at the end of the full expression names a
// closed descriptor, which the kernel can give to a later open.  The ring
// refuses the borrow of a temporary.

#include <fixy/os/Io.h>

int main() {
    [[maybe_unused]] fixy::io::IoRingRef const dangling = fixy::io::IoUringRing{}.ref();
    return 0;
}
