// The compile-time checks of fixy/os/ThpMode.h.

#include <fixy/os/ThpMode.h>

namespace fixy::pages {

// The modes always and madvise give huge pages to some range, and never to
// none.
static_assert(gives_huge_pages(ThpMode::always) && gives_huge_pages(ThpMode::madvise));
static_assert(!gives_huge_pages(ThpMode::never));

}  // namespace fixy::pages
