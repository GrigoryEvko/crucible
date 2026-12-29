#pragma once

// The mints of the binary session core.  Each mint states the gate of its
// session, and the door of the mints of fixy/session/Handle.h opens the
// session.
//
// mint_permissioned_session spends a hold of a token for each tag of its
// set.
// mint_forked_channel makes a channel and starts its two sides on two
// threads, and mint_test_channel gives a test the two ends of a channel.
// mint_session and with_session of fixy/session/Entry.h open a session
// with the empty permission set.
//
// Each mint takes the execution context of the caller.  Its gate admits
// the effect row of each payload of the protocol in that context, and no
// mint opens a session with no context.

#include <fixy/session/Admission.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Protocol.h>
#include <fixy/session/Stepping.h>

#include <foundation/Linear.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/DoorGates.h>
#include <foundation/permissions/PermSet.h>
#include <foundation/permissions/Permission.h>

#include <type_traits>
#include <utility>

namespace fixy::session {

// ── A session that starts with permissions ───────────────────────────
//
// The permission set of a handle names the regions whose tokens its
// messages can move.  mint_session starts with the empty set.
// mint_permissioned_session spends a hold of one token for each tag, and
// starts the session with the set of those tokens.  Each element of the set is the
// type of its token, with its brand (fixy/session/Classification.h).  It
// returns the first handle, which carries the set as a type and keeps the
// tokens in its slots.  Each step that moves a token takes it out of the
// slots, so the caller gives the value of a marker and never its token.  This
// is the CSL frame rule at the start of a session: the set of the handle is
// backed by tokens that no other holder has, and each region has one owner
// (Actris per-message resources).
//
// The gate is one concept, CtxFitsSessionFrom, for every set of tokens.  The
// context is an execution context, and it admits the permission row of
// each tag (foundation/permissions/Permission.h).  The tags are distinct.
// The protocol is runnable, the Resource is a SessionResource, and the
// permission flow of the whole protocol closes from the set of the
// tokens, on every branch.  So each marker of the protocol names the brand
// of the token that it moves.  The context holds each effect that a payload
// of the protocol carries, and the row of each permission that the
// protocol delivers to the endpoint (CtxAdmitsProtocolRow).  This mint
// asks for one token or more.  mint_session of fixy/session/Entry.h reads
// the same concept with no token.
//
// The tokens come in one PermHold of fixy/session/Flow.h, which
// mint_permission_hold makes from the tokens.  A hold whose set holds an
// open loan or a share holds an element that is no token, and the gate
// refuses it.  So the site of the mint is the last parameter, as for each
// other mint, and the session records the place of the call of the mint.
// Complexity: linear in the size of the protocol, at compile time.

template <typename Proto, AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Resource,
          typename... Tokens>
    requires CtxFitsPermissionedSession<Ctx, Proto, Resource, Tokens...>
[[nodiscard]] constexpr auto mint_permissioned_session(Ctx const& ctx, Resource resource,
                                                       PermHold<::foundation::permissions::PermSet<Tokens...>> hold,
                                                       MintSite site = {}) noexcept {
    return detail::late_door_t<SessionMintDoor, Proto>::template open_permissioned<Proto, Policy>(
        ctx, std::forward<Resource>(resource), std::move(hold), site);
}

template <typename Proto, AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Resource,
          typename... Tokens>
    requires RefusedForItsBorrow<Resource>
void mint_permissioned_session(Ctx const&, Resource, PermHold<::foundation::permissions::PermSet<Tokens...>>,
                               MintSite = {}) = delete(CRUCIBLE_RESOURCE_KEEPS_A_BORROW_REFUSAL);

// ── Channels ─────────────────────────────────────────────────────────
//
// A channel has two endpoints.  If one thread holds the two endpoints, it
// can wait on one for a message that only the other can send, and it
// waits forever.  LinearActris excludes this by the forest condition:
// the program makes a channel only when it starts a thread, and gives
// one endpoint to each side.  mint_forked_channel is that shape.  No
// public mint in this header gives the two endpoints to one caller.

template <typename Proto, typename ResourceA, typename ResourceB>
void mint_channel(ResourceA, ResourceB) noexcept =
    delete("[Channel_Needs_A_Fork] mint_channel<Proto>(resource_a, resource_b) is removed.  It gives the two "
           "endpoints of one channel to one caller, and a caller that holds the two endpoints can wait on one of "
           "them for a message that only the other can send.  Use mint_forked_channel<Proto, SelfTag, "
           "PeerTag>(ctx, parent, resource_self, resource_peer, self_body, peer_body), which gives each endpoint "
           "to its own thread.  A one-thread test that needs the two endpoints uses mint_test_channel with a "
           "test context.");

// Makes a channel and starts its two sides on two threads through
// mint_permission_fork of fixy/concurrent/PermissionFork.h.  The parent
// permission splits into SelfTag and PeerTag.  The self body runs Proto
// over self_resource, and the peer body runs the dual over peer_resource.
// Each body gets its endpoint, the fork's view of its child permission
// and the context, and must return its endpoint at End.  The call returns
// the parent permission after the two threads join, or the refusal of a
// start that ran no side (ForkedChannelResult of fixy/session/Handle.h).
// The refusal holds the error number and the parent, and the mint has
// released the two records of the channel.
//
// No thread holds the two endpoints when the mint makes them.  Each
// endpoint exists in the thread that runs its body, so ownership is a
// tree: the caller owns the two threads, and each thread owns one
// endpoint.  This is the shape the forest condition of LinearActris asks
// for.  A body can still move its handle to another thread through
// shared memory, and then the forest condition does not hold.  The
// brand makes the body get its own handle back before it can return.
template <typename Proto, typename SelfTag, typename PeerTag, AbandonmentPolicy Policy = DefaultAbandonmentPolicy,
          typename Ctx, typename Parent, typename Brand, typename ResourceSelf, typename ResourcePeer,
          typename SelfBody, typename PeerBody>
    requires CtxFitsForkedSides<Ctx, Proto, dual_of_t<Proto>, Parent, Brand, SelfTag, PeerTag, Policy, ResourceSelf,
                                ResourcePeer, SelfBody, PeerBody>
[[nodiscard]] ForkedChannelResult<Parent, Brand>
mint_forked_channel(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                    ResourceSelf self_resource, ResourcePeer peer_resource, SelfBody self_body, PeerBody peer_body,
                    MintSite site = {}) noexcept {
    ::foundation::linear::lend_kept(self_body);
    ::foundation::linear::lend_kept(peer_body);
    return detail::late_door_t<SessionMintDoor, Proto>::template fork_channel<Proto, dual_of_t<Proto>, SelfTag, PeerTag,
                                                                              Policy>(
        ctx, std::move(parent), std::forward<ResourceSelf>(self_resource), std::forward<ResourcePeer>(peer_resource),
        std::move(self_body), std::move(peer_body), site);
}

// A plain Resource that owes a consume binds to this overload, so the refusal
// gives its reason: the thread of a side drops its Resource at End.
template <typename Proto, typename SelfTag, typename PeerTag, AbandonmentPolicy Policy = DefaultAbandonmentPolicy,
          typename Ctx, typename Parent, typename Brand, typename ResourceSelf, typename ResourcePeer,
          typename SelfBody, typename PeerBody>
    requires PlainSessionResource<ResourceSelf> && PlainSessionResource<ResourcePeer>
              && (!EndsWithNoConsumer<ResourceSelf> || !EndsWithNoConsumer<ResourcePeer>)
void mint_forked_channel(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                         ResourceSelf self_resource, ResourcePeer peer_resource, SelfBody self_body, PeerBody peer_body,
                         MintSite site = {}) = delete(CRUCIBLE_SESSION_DROPS_RESOURCE_REFUSAL);

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).  The
// thread of a side calls its body with no consume.  The overload tests no
// call of a body, as the twin of call_lent does: ForkedEndpointCall refuses a
// linear body.
template <typename Proto, typename SelfTag, typename PeerTag, AbandonmentPolicy Policy = DefaultAbandonmentPolicy,
          typename Ctx, typename Parent, typename Brand, typename ResourceSelf, typename ResourcePeer,
          typename SelfBody, typename PeerBody>
    requires CtxFitsForkedEnds<Ctx, Proto, dual_of_t<Proto>, Parent, SelfTag, PeerTag, ResourceSelf, ResourcePeer>
              && (::foundation::core::LinearBody<SelfBody> || ::foundation::core::LinearBody<PeerBody>)
void mint_forked_channel(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                         ResourceSelf self_resource, ResourcePeer peer_resource, SelfBody self_body, PeerBody peer_body,
                         MintSite site = {}) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// Bodies that hold no linear value, with a body that stores a borrow outside
// its call, bind to this overload, so the refusal gives its reason
// (StoringBody of foundation/core/DoorGates.h).
template <typename Proto, typename SelfTag, typename PeerTag, AbandonmentPolicy Policy = DefaultAbandonmentPolicy,
          typename Ctx, typename Parent, typename Brand, typename ResourceSelf, typename ResourcePeer,
          typename SelfBody, typename PeerBody>
    requires CtxFitsForkedEnds<Ctx, Proto, dual_of_t<Proto>, Parent, SelfTag, PeerTag, ResourceSelf, ResourcePeer>
              && ::foundation::core::ArmsHoldNoLinearValue<SelfBody, PeerBody>
              && (::foundation::core::StoringBody<SelfBody> || ::foundation::core::StoringBody<PeerBody>)
              && detail::ForkedEndpointCall<SelfBody, Proto, ResourceSelf, Policy, SelfTag, Brand,
                                            ::fixy::concurrent::fork_child_context_t<Ctx, 0>>
              && detail::ForkedEndpointCall<PeerBody, dual_of_t<Proto>, ResourcePeer, Policy, PeerTag, Brand,
                                            ::fixy::concurrent::fork_child_context_t<Ctx, 1>>
void mint_forked_channel(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                         ResourceSelf self_resource, ResourcePeer peer_resource, SelfBody self_body, PeerBody peer_body,
                         MintSite site = {}) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// The two ends of one channel to one caller, for a test that drives the
// two sides on one thread.  The context gate, CtxFitsTestChannel of
// fixy/session/Admission.h, admits only a context that holds the Test
// capability.  The mint and its door state one gate, CtxFitsTestEnds of
// fixy/session/Handle.h.  The mint gives a Result: the two ends, or an
// UntrackedChannel with the two Resources when the table of the watch has
// no free record for an end.
template <typename Proto, AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename ResourceA,
          typename ResourceB>
    requires CtxFitsTestEnds<Ctx, Proto, ResourceA, ResourceB>
[[nodiscard]] constexpr auto mint_test_channel(Ctx const& ctx, ResourceA resource_a, ResourceB resource_b,
                                               MintSite site = {}) noexcept {
    return detail::late_door_t<SessionMintDoor, Proto>::template open_test_channel<Proto, Policy>(
        ctx, std::forward<ResourceA>(resource_a), std::forward<ResourceB>(resource_b), site);
}

template <typename Proto, AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename ResourceA,
          typename ResourceB>
    requires(RefusedForItsBorrow<ResourceA> || RefusedForItsBorrow<ResourceB>)
void mint_test_channel(Ctx const&, ResourceA, ResourceB,
                       MintSite = {}) = delete(CRUCIBLE_RESOURCE_KEEPS_A_BORROW_REFUSAL);

}  // namespace fixy::session
