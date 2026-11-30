// A trusted mint takes the key of mint_trusted_refinement_key first.  A call
// with no key does not compile, so each call of the trusted mint spells the
// door of the key.

#include <fixy/Refined.h>

int main() { return fixy::mint_refined_trusted<fixy::positive>(-1).value(); }
