// A gate reads the UmwaitC01 tier of a Wait band as evidence that the wait
// stayed out of the kernel, so its mint takes the key of mint_wait_key
// first.  A mint with no key does not compile, and the deleted form gives
// the reason.

#include <fixy/Bands.h>

int main() { return fixy::mint_band<fixy::wait::UmwaitC01<int>>(7).peek(); }
