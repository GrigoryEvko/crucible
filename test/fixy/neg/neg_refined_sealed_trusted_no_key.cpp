// The trusted mint of the sealed refinement takes a TrustedRefinementKey
// first.  A call with no key does not compile.

#include <fixy/Refined.h>

int main() { return fixy::mint_sealed_refined_trusted<fixy::positive>(-1).value(); }
