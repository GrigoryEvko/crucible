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

// The branch of each decorator asks StoresNoBorrowOutside of its handler, as
// the branch of the plain handle does.  This header includes the header of each
// decorator.  A handler that captures by reference an Option of a View can keep
// a View past the call, so each branch refuses it.  A handler with no such
// capture passes.
struct Self {};
struct Peer {};
struct Wire {
    static constexpr SessionReach session_reach = SessionReach::Local;
    int count = 0;
};
struct NamesNoWord {
    ::fixy::Option<LabelWord> operator()(Wire&) const noexcept { return ::fixy::none; }
};
using Choice = Offer<End, End>;
using Asked = Select<End, End>;
using NoPermissions = ::foundation::permissions::EmptyPermSet;
template <class Resource>
using PlainHead = SessionHandle<Choice, Resource, void, check::Enforced, NoPermissions>;
using TestCtx = decltype(::foundation::effects::testing::foreground());
using ReplayedHead = Replayed<PlainHead<NamedCursor>>;
using RecordedHead = Recorded<PlainHead<Wire>>;
using CheckpointHead =
    decltype(mint_checkpoint_session<Choice, Asked>(std::declval<TestCtx const&>(), std::declval<Wire>()));
using WatchedHead = CrashWatched<PlainHead<Wire>, Self, Peer, ReliableSet<Peer>, TestCtx>;

struct KeepsAView {
    ::fixy::Option<::fixy::View<int const>>& kept;
    template <class Next>
    void operator()(Next next) const noexcept {
        static_cast<void>(std::move(next).close());
    }
};
struct EndsTheHandle {
    template <class Next>
    void operator()(Next next) const noexcept {
        static_cast<void>(std::move(next).close());
    }
};
template <class Head, class Handler, class... Reads>
inline constexpr bool branches_v = requires(Head head, Handler handler, Reads... reads) {
    std::move(head).branch(std::move(reads)..., std::move(handler));
};
static_assert(branches_v<ReplayedHead, EndsTheHandle> && !branches_v<ReplayedHead, KeepsAView>);
static_assert(branches_v<RecordedHead, EndsTheHandle, NamesNoWord>
              && !branches_v<RecordedHead, KeepsAView, NamesNoWord>);
static_assert(branches_v<CheckpointHead, EndsTheHandle, NamesNoWord>
              && !branches_v<CheckpointHead, KeepsAView, NamesNoWord>);
static_assert(branches_v<WatchedHead, EndsTheHandle, NamesNoWord> && !branches_v<WatchedHead, KeepsAView, NamesNoWord>);

}  // namespace fixy::session::detail::replay_checks
