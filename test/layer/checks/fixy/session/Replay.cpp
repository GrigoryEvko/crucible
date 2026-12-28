// The compile-time checks of fixy/session/Replay.h.

#include <fixy/session/Replay.h>

#include <foundation/Transfer.h>

namespace fixy::session::detail::replay_checks {

using NamedCursor = ReplayCursor<hashes_by_name>;
using NumberedCursor = ReplayCursor<hashes_by_number>;

// A cursor names the events of its log, so a step lends it as const, and a
// session still takes it.
static_assert(std::is_same_v<LentResource<NamedCursor>, NamedCursor const>
              && std::is_same_v<LentResource<NumberedCursor>, NumberedCursor const>);
static_assert(PlainSessionResource<NamedCursor> && PlainSessionResource<NumberedCursor>);

// A step moves the place of a const cursor, so two threads with a reference to
// one const cursor would write it at the same time.  A cursor moves to another
// thread as a whole.
static_assert(!::foundation::transfer::Shareable<NamedCursor> && !::foundation::transfer::Shareable<NumberedCursor>);
static_assert(::foundation::transfer::Sendable<NamedCursor> && ::foundation::transfer::Sendable<NumberedCursor>);

}  // namespace fixy::session::detail::replay_checks
