// A gate reads the Pool tier of an AllocClass band as evidence that no
// allocator ran, so its mint takes the key of mint_alloc_class_key first.  A
// mint with no key does not compile, and the deleted form gives the reason.

#include <fixy/Bands.h>

int main() { return fixy::mint_band<fixy::alloc_class::Pool<int>>(7).peek(); }
