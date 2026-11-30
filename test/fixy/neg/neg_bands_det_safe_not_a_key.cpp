// The mint of a DetSafe band above its bottom takes a key of
// mint_det_safe_key, and no other value converts to a key.  A mint with an
// integer in the place of the key does not compile.

#include <fixy/Bands.h>

int main() { return fixy::mint_band<fixy::det_safe::Pure<int>>(0, 7).peek(); }
