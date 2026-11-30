// A commit door reads the PER_FLEET tier of an OpaqueLifetime band as
// evidence that the region lives past one request, so its mint takes the key
// of mint_opaque_lifetime_key first.  A mint with no key does not compile,
// and the deleted form gives the reason.

#include <fixy/Bands.h>

int main() { return fixy::mint_band<fixy::opaque_lifetime::PerFleet<int>>(7).peek(); }
