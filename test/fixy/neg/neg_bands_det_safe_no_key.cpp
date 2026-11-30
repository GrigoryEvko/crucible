// A gate reads the Pure tier of a DetSafe band as evidence, so its mint
// takes the key of mint_det_safe_key first.  A mint with no key does not
// compile, and the deleted form gives the reason.

#include <fixy/Bands.h>

int main() { return fixy::mint_band<fixy::det_safe::Pure<int>>(7).peek(); }
