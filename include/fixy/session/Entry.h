#pragma once

// The context-bound entry points of a session that starts with no
// permission.  mint_session gives the first handle to the caller.
// with_session gives the first handle to a body, and gives the Resource
// back when the body brings the session to End.
//
// ── The gate ────────────────────────────────────────────────────────
//
// CtxFitsSession is CtxFitsSessionFrom of fixy/session/Admission.h with no
// tag, so it is the gate of mint_permissioned_session at the empty set.
// The two mints cannot drift apart, because they read one concept.  With
// no tag, the context part of the gate asks only that the context is an
// execution context: no tag brings a permission row for the context to
// admit.
//
// The gate also asks that the context holds each effect that a payload of
// the protocol carries (CtxAdmitsProtocolRow of fixy/session/Admission.h).
// A context with no Alloc capability cannot start a session whose
// messages carry an Alloc computation, in either direction, or in a
// protocol that the session delegates.  The context must also admit the
// row of each permission that a receive of the protocol delivers.  A
// context with no IO capability cannot receive a token of a region whose
// touch does IO.
//
// ── A channel handle as the Resource ────────────────────────────────
//
// A handle of a permissioned channel is move-only, so it is an owned
// SessionResource.  with_session takes the handle by value, keeps it in
// the session for the whole body, and returns it when the body closes the
// session.  This is a loan by move: while the body runs, the caller holds
// only a moved-from handle, which reaches no channel.  So the session and
// the caller never act on the channel at the same time, and the session
// never holds a pointer that the channel handle can outlive or move away
// from.  A raw pointer to the channel handle stays refused by
// SessionResource.
//
// The body must return a handle at End, and only a handle with the brand
// of this call, so the session cannot outlive the body (Thiemann, ICFP
// 2023).  A body that returns early, keeps the handle somewhere else, or
// returns the End handle of another session does not compile.
//
// A loop protocol reaches End only through a branch that ends it, for
// example Loop<Select<Send<T, Continue>, End>>.  A body that streams takes
// the first branch for each message and the last branch to stop.
//
// Complexity: linear in the size of the protocol, at compile time.  At
// run time each step moves the Resource once.

#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>

#include <foundation/effects/Ctx.h>
#include <foundation/permissions/PermSet.h>

#include <type_traits>
#include <utility>

namespace fixy::session {

// The gate of mint_session: the gate of a session that starts with the
// empty permission set.
template <typename Ctx, typename Proto, typename Resource>
concept CtxFitsSession = CtxFitsSessionFrom<Ctx, Proto, Resource>;

// Returns the first handle of Proto over the Resource, with the empty
// permission set.  A Proto that starts with a Loop is unrolled one
// iteration.  The gate is the gate of the door member
// SessionMintDoor::open, stated by its name.
template <typename Proto, AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Resource>
    requires CtxFitsSession<Ctx, Proto, Resource>
[[nodiscard]] constexpr auto mint_session(Ctx const& ctx, Resource resource, MintSite site = {}) noexcept {
    // Forwarding `site` keeps the caller's site in the abandonment
    // diagnostic and in the record of the watch, although the unroll inserts
    // an intermediate handle whose own default location would otherwise win.
    return detail::late_door_t<SessionMintDoor, Proto>::template open<Proto, Policy, Ctx, Resource>(
        ctx, std::forward<Resource>(resource), site);
}

// A Resource that can keep a borrow of a local of its transport gets no
// session (KeepsNoLentBorrow of fixy/session/Admission.h).
template <typename Proto, AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Resource>
    requires RefusedForItsBorrow<Resource>
void mint_session(Ctx const&, Resource, MintSite = {}) = delete(CRUCIBLE_RESOURCE_KEEPS_A_BORROW_REFUSAL);

// A carrier that states no reach gets no session, and a carrier that leaves
// its process gets no protocol with no versions (CarrierFitsReach of
// fixy/session/Admission.h).  Each refusal names its rule.  A pole of a
// channel is no plain carrier, and the gate of mint_session refuses it with
// its own reason.
template <typename Proto, AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Resource>
    requires PlainSessionResource<Resource> && (!CarrierStatesReach<Resource>)
void mint_session(Ctx const&, Resource, MintSite = {}) = delete(
    "[Carrier_States_No_Reach] the carrier of a session states how far it moves a message, with a static constexpr "
    "member session_reach of the type fixy::session::SessionReach: Local, Process or Host.  A carrier that forgot it "
    "could leave its process with a protocol that has no versions.");
template <typename Proto, AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Resource>
    requires PlainSessionResource<Resource> && CarrierLeavesItsProcess<Resource> && (!is_versioned_v<Proto>)
void mint_session(Ctx const&, Resource, MintSite = {}) =
    delete("[Unversioned_Protocol_On_A_Wire] the carrier leaves its process, so its two ends can be two builds of two "
           "versions.  Give the protocol a Versioned at its root (fixy/session/Protocol.h), and open the session with "
           "mint_versioned_session.");

namespace detail {

// True when the first fault of the versions of the protocol is a label with
// no stable_number.
[[nodiscard]] consteval bool has_wire_label_without_number(std::meta::info protocol) {
    namespace tr = ::fixy::session::transition;
    return tr::first_version_fault(protocol_registry, protocol).fault == tr::version_fault::label_without_number;
}

}  // namespace detail

// A label of a protocol over a carrier that leaves its process goes on the
// wire as its word, and a label with no number would have the hash of its
// name as its word, which a rename moves between two builds.  So such a
// label refuses the mint with the name of its rule.
template <typename Proto, AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Resource>
    requires PlainSessionResource<Resource> && CarrierLeavesItsProcess<Resource> && is_versioned_v<Proto>
              && (detail::has_wire_label_without_number(^^Proto))
void mint_session(Ctx const&, Resource, MintSite = {}) =
    delete("[Wire_Label_Without_Number] the carrier leaves its process, and a label of the protocol declares no "
           "stable_number, so its wire word would be the hash of its name, which a rename moves between two builds.  "
           "Give each label of the protocol a stable_number (foundation/reflect/StableNumber.h).");

// The gate of the context-bound callback: the gate of mint_session, and a
// body that returns the End handle of its own session, which opens on the
// thread of the context.
template <typename Ctx, typename Proto, typename Resource, typename Policy, typename Body>
concept CtxFitsSessionBody = CtxFitsSession<Ctx, Proto, Resource>
                          && SessionBody<Body, Proto, Resource, Policy, ::foundation::effects::brand_of_t<Ctx>>
                          && check::CtxOfPolicyThread<Ctx, Policy>;

// Runs Proto over the Resource inside the body, and returns the Resource
// that the End handle gives back.  The library owns the handle.  It builds
// the first handle, gives it to the body, takes back the handle that the
// body returns, and closes it.
//
// Every handle of the session carries the type of the body as its brand,
// and the entry point accepts back only a handle with that brand.  A body
// cannot mint a new session, walk it to End and return it in its place,
// because no public mint makes a branded handle.
//
// The calling thread runs the body and closes the session, so each handle
// of the session lives on that thread.  The session opens under the owned
// form of the policy on the thread of the context
// (check::detail::owned_policy_t of fixy/session/Stepping.h):
// check::Enforced gives check::Pinned of the brand of that thread, and
// check::Cancel gives check::PinnedCancel of that brand.  A step then makes
// no holder check, and no door of foundation/Transfer.h moves a handle of the
// body to another thread.  A context of calling_thread names no thread, so
// the type cannot prove the thread there.  Under it the session keeps the
// tracked policy, with its holder check at each step.
template <typename Proto, AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Resource,
          typename Body>
    requires CtxFitsSessionBody<Ctx, Proto, Resource, Policy, Body>
[[nodiscard]] constexpr Resource
with_session(Ctx const& ctx, Resource resource, Body body, MintSite site = {}) noexcept(
    ::foundation::linear::OnceNothrowClosure<
        Body, detail::owned_head_t<Proto, Resource, Policy, Body, ::foundation::effects::brand_of_t<Ctx>>>) {
    return SessionMintDoor::run<Proto, Policy, Ctx, Resource>(ctx, std::forward<Resource>(resource), std::move(body),
                                                              site);
}

template <typename Proto, AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Resource,
          typename Body>
    requires RefusedForItsBorrow<Resource>
void with_session(Ctx const&, Resource, Body, MintSite = {}) = delete(CRUCIBLE_RESOURCE_KEEPS_A_BORROW_REFUSAL);

// A body that stores a borrow outside its call binds to this overload, so the
// refusal gives its reason (SessionBody of fixy/session/Handle.h).
template <typename Proto, AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Resource,
          typename Body>
    requires CtxFitsSession<Ctx, Proto, Resource> && (!::foundation::core::StoresNoBorrowOutside<Body>)
void with_session(Ctx const&, Resource, Body, MintSite = {}) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

}  // namespace fixy::session
