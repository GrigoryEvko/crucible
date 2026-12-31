// The compile-time checks of foundation/core/StaticText.h.

#include <foundation/core/StaticText.h>

#include <foundation/core/BumpArena.h>
#include <foundation/core/CaptureStore.h>

namespace foundation::core {

// The site form gives the text of the file of a site, as the watch of
// fixy/session/Watch.h stores it, and the view reads it to its zero.
static_assert(StaticText{Site{"checks/foundation/core/StaticText.cpp"}}.view()
              == "checks/foundation/core/StaticText.cpp");
static_assert(StaticText{Site{}}.view().size() != 0);

// The atomic cell of a StaticText reads its word protocol.
static_assert(detail::HasAtomicWord<StaticText>);

// The text lives as long as the process, so each check of a life takes it.
struct[[= ::foundation::brand::arena_family_brand{}]] TextFamily final {};
static_assert(ArenaKeeps<StaticText, TextFamily> && ArenaKeeps<Option<StaticText>, TextFamily>);
static_assert(BorrowsOnlyFromCalls<StaticText> && FrameResult<StaticText, TextFamily>);
static_assert(::foundation::transfer::SendableBeside<StaticText> && ::foundation::transfer::SendableOwned<StaticText>);
static_assert(LentElement<Option<StaticText>>);
// A TextView can name a text that ends, so no check takes it.
static_assert(!ArenaKeeps<TextView, TextFamily> && !BorrowsOnlyFromCalls<TextView>);
static_assert(!::foundation::transfer::SendableBeside<TextView> && !::foundation::transfer::SendableOwned<TextView>);

}  // namespace foundation::core
