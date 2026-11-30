// The trusted mint of the sealed refinement takes the key of
// mint_trusted_refinement_key first.  A call with no key does not compile.

#include <fixy/Refined.h>

int main() { return fixy::mint_sealed_refined_trusted<fixy::positive>(-1).value(); }
