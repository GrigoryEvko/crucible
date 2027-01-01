// The compile-time checks of fixy/os/ThpMode.h.

#include <fixy/os/ThpMode.h>

namespace fixy::pages {

// The modes always and madvise give huge pages to some range, and never to
// none.
static_assert(gives_huge_pages(ThpMode::always) && gives_huge_pages(ThpMode::madvise));
static_assert(!gives_huge_pages(ThpMode::never));

// A fault with the advice waits under each setting that names it, and also under always.
static_assert(waits_for_compaction_with_advice(ThpDefrag::always)
              && waits_for_compaction_with_advice(ThpDefrag::madvise)
              && waits_for_compaction_with_advice(ThpDefrag::defer_and_madvise));
static_assert(!waits_for_compaction_with_advice(ThpDefrag::defer)
              && !waits_for_compaction_with_advice(ThpDefrag::never));

}  // namespace fixy::pages
