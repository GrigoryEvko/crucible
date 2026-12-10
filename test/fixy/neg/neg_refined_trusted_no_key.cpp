// A trusted mint takes a TrustedRefinementKey first.  A call with no key does
// not compile, so each call of the trusted mint takes a key of a grant or of
// the test door.

#include <fixy/Refined.h>

int main() { return fixy::mint_refined_trusted<fixy::positive>(-1).value(); }
