// The compile-time checks of fixy/os/MemoryHelper.h.

#include <fixy/os/MemoryHelper.h>

namespace fixy::pages {

// A helper that ends at the limit of its start would start again at the next take.
static_assert(kHelperEndBytes < kHelperStartBytes, "a helper ends at fewer held bytes than the ones that start it");
static_assert(kHelperEndBytes.raw() != 0, "a helper ends only below its limit, so with a limit of zero it never ends");

}  // namespace fixy::pages
