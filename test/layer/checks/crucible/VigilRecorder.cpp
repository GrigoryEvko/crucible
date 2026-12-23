// The compile-time checks of crucible/VigilRecorder.h.

#include <crucible/VigilRecorder.h>

namespace crucible {

// The recorder keeps a borrow of the Vigil whose base it is, so it has no copy
// and no move.
static_assert(!__is_constructible(VigilRecorder, VigilRecorder const&)
              && !__is_constructible(VigilRecorder, VigilRecorder&&));
static_assert(!__is_assignable(VigilRecorder&, VigilRecorder const&)
              && !__is_assignable(VigilRecorder&, VigilRecorder&&));

// Only a Vigil makes a recorder and ends it.  So each recorder is the base of a
// Vigil, and the borrow of the Vigil names a live object.
static_assert(!__is_constructible(VigilRecorder, Vigil&) && !__is_destructible(VigilRecorder));

// Only the nest doors of the recorder make a nest, and a nest stays in its place.
static_assert(!__is_constructible(VigilOpNest, VigilRecorder&, VigilFgCtx const&));
static_assert(!__is_constructible(VigilOpNest, VigilOpNest const&) && !__is_constructible(VigilOpNest, VigilOpNest&&));

}  // namespace crucible
