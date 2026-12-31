// The borrow of a ring that ends at the end of the full expression names a
// closed descriptor, which the kernel can give to a later open.  The ring
// refuses the borrow of a temporary.  The fixture only compiles, so the
// function that gives the temporary ring has no body.

#include <fixy/os/Io.h>

fixy::io::IoUringRing<fixy::io::RingShape{.sq_entries = 8, .cq_entries = 16}> take_ring() noexcept;

int main() {
    [[maybe_unused]] fixy::io::IoRingRef const dangling = take_ring().ref();
    return 0;
}
