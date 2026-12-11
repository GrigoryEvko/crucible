// The compile-time checks of fixy/session/Delegate.h.

#include <fixy/session/Delegate.h>
#include <foundation/Transfer.h>

namespace fixy::session {

static_assert(detail::is_sealed_passkey<DelegationKey>(),
              "a passkey is final, has a private user-provided constructor, no copy, no move and a user-provided "
              "destructor, so no route but its one friend makes it");

}  // namespace fixy::session

namespace fixy::session::detail::delegatable_armed_witness {
struct Wire {};
using Loose = SessionHandle<End, Wire, void, DefaultAbandonmentPolicy, ::foundation::permissions::EmptyPermSet>;
using Branded =
    SessionHandle<End, Wire, brand_ctx_t<Wire>, DefaultAbandonmentPolicy, ::foundation::permissions::EmptyPermSet>;
using InLoop = SessionHandle<End, Wire, Loop<Send<int, Continue>>, DefaultAbandonmentPolicy,
                             ::foundation::permissions::EmptyPermSet>;
struct LoopName {};
using InRec = SessionHandle<End, Wire, Rec<LoopName, Send<int, Var<LoopName>>>, DefaultAbandonmentPolicy,
                            ::foundation::permissions::EmptyPermSet>;
// A loop context that holds an entry set: the iteration gives the set back,
// so the handle stays in its loop.
struct HeldRegion {
    using permission_row = ::foundation::effects::Row<>;
};
using HeldToken = ::foundation::permissions::Permission<HeldRegion, Wire>;
using InFrame =
    SessionHandle<End, Wire, LoopFrame<Loop<Send<int, Continue>>, ::foundation::permissions::PermSet<HeldToken>, void>,
                  DefaultAbandonmentPolicy, ::foundation::permissions::EmptyPermSet>;
}  // namespace fixy::session::detail::delegatable_armed_witness

static_assert(::fixy::session::DelegatableHandle<::fixy::session::detail::delegatable_armed_witness::Loose>);
// A handle inside a Loop or a Rec with no entry set delegates at its closed
// position.
static_assert(::fixy::session::DelegatableHandle<::fixy::session::detail::delegatable_armed_witness::InLoop>
              && ::fixy::session::DelegatableHandle<::fixy::session::detail::delegatable_armed_witness::InRec>);

// A hand-off delegates, by the role of its payload rule.  The armed cell
// of the query in fixy/session/Flow.h cannot name the hand-off, because
// that header does not include this one.
static_assert(::fixy::session::payload_conveys_delegation_v<::fixy::session::DelegatedSession<
                  ::fixy::session::End, ::fixy::session::detail::delegatable_armed_witness::Wire,
                  ::fixy::session::DefaultAbandonmentPolicy, ::foundation::permissions::EmptyPermSet>>);
static_assert(!::fixy::session::DelegatableHandle<int>
              && !::fixy::session::DelegatableHandle<::fixy::session::detail::delegatable_armed_witness::Branded>
              && !::fixy::session::DelegatableHandle<::fixy::session::detail::delegatable_armed_witness::InFrame>);

// A hand-off moves its endpoint to the thread of its recipient, so the
// endpoint under the tracked policy is Sendable and holds no borrow
// (foundation/Transfer.h).  The policy keeps a HandleSite, whose file is a
// text of static storage.
namespace fixy::session::detail::delegatable_armed_witness {
using Handed = DelegatedSession<End, Wire, DefaultAbandonmentPolicy, ::foundation::permissions::EmptyPermSet>;
}  // namespace fixy::session::detail::delegatable_armed_witness
static_assert(::foundation::transfer::Sendable<::fixy::session::detail::delegatable_armed_witness::Handed>
              && ::foundation::transfer::SendableOwned<::fixy::session::detail::delegatable_armed_witness::Handed>);
static_assert(::foundation::transfer::Sendable<::fixy::session::check::Enforced>
              && ::foundation::transfer::SendableOwned<::fixy::session::check::Cancel>);

// The two traits are aliases, and the roster walk of
// foundation/contracts/ArmedRoster.h finds class templates only.  These two
// assertions read the two cells.
static_assert(::foundation::contracts::armed_cell_holds_v<::fixy::session::is_delegate>);
static_assert(::foundation::contracts::armed_cell_holds_v<::fixy::session::is_accept>);
