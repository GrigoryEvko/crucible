// The trusted mint of the sealed refinement takes a key of
// mint_trusted_refinement_key, and no other value converts to a key.  A call
// with an integer in the place of the key does not compile.

#include <fixy/Refined.h>

int main() { return fixy::mint_sealed_refined_trusted<fixy::positive>(0, -1).value(); }
