#pragma once

// ── A forked channel whose sides are related by asynchronous subtyping ─
//
// mint_forked_channel makes a channel whose two sides are exact duals.
// A side can also run a protocol that sends ahead of its peer, when the
// channel buffers the messages that it sends ahead.  The asynchronous
// relation of fixy/session/Subtype.h admits such a pair up to a capacity.
// The capacity is the number of messages the channel holds in one
// direction.
//
// A check at a capacity that the channel does not have is not sound.  A
// pair that the check admits at capacity 4 can deadlock on a channel of
// capacity 1, because each side then waits on a full buffer.  So this
// mint does not take the capacity from the caller.  It reads the capacity
// that the two Resources state, and it runs the check at that capacity.
//
// A Resource states its capacity with a static constant member:
//
//   struct RingEnd {
//       static constexpr std::size_t channel_capacity = 1;
//       ...
//   };
//
// The two Resources of one channel must state the same capacity.  A
// Resource that states none is refused, because the mint then has no
// capacity it can trust.
//
// The rest of the mint is the fork shape of mint_forked_channel: each
// side runs on its own thread with its own endpoint, and each body
// returns its endpoint at End.  The mint reaches the fork through
// SessionMintDoor::fork_channel of fixy/session/Handle.h.  Its gate admits
// exact duals or a registered side relation (ChannelSidesAgree of
// fixy/session/Admission.h), and this header registers the relation of
// this mint in the family async of side_relations.  So the core includes
// no header of the asynchronous relation, and a unit that does not include
// this header has no fork of two sides that are not duals.

#include <fixy/concurrent/PermissionFork.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Subtype.h>

#include <foundation/Linear.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/DoorGates.h>
#include <foundation/permissions/PermSet.h>
#include <foundation/permissions/Permission.h>

#include <concepts>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace fixy::session {

// StatesChannelCapacity and StatesOneChannelCapacity are in
// fixy/session/Subtype.h, because the asynchronous relation reads its
// capacity from the same channel type.

// The gate of the asynchronous fork-shaped mint.  Each side is runnable,
// its permission flow closes, the context admits the row of each side
// (CtxAdmitsChannelRow of fixy/session/Admission.h), the two Resources
// state one capacity, each side refines the dual of the other side at
// that capacity, and the context may start the fork.
//
// The relation asks for both directions because refinement keeps each
// exit, and duality does not keep that property.  A side that waits for a
// stop refines the dual of a peer that never sends it.  The peer does not
// refine the dual of that side, because the peer drops the exit.
template <typename Ctx, typename SelfProto, typename PeerProto, typename Parent, typename SelfTag, typename PeerTag,
          typename ResourceSelf, typename ResourcePeer>
concept CtxFitsAsyncForkedChannel =
    WellFormedRunnableProtocol<SelfProto> && WellFormedRunnableProtocol<PeerProto>
    && PermissionFlowCloses<SelfProto, ::foundation::permissions::EmptyPermSet>
    && PermissionFlowCloses<PeerProto, ::foundation::permissions::EmptyPermSet>
    && CtxAdmitsChannelRow<Ctx, SelfProto, PeerProto> && StatesOneChannelCapacity<ResourceSelf, ResourcePeer>
    && SubtypeAsync<SelfProto, dual_of_t<PeerProto>, ResourceSelf>
    && SubtypeAsync<PeerProto, dual_of_t<SelfProto>, ResourcePeer>
    && ::fixy::concurrent::CtxFitsPermissionFork<Ctx, Parent, SelfTag, PeerTag>;

// Makes a channel whose self side runs SelfProto and whose peer side runs
// PeerProto, and starts the two sides on two threads.  The call returns
// the parent permission after the two threads join.  The deadlock-freedom
// scope of fixy/session/Handle.h applies: ownership must stay a forest.
template <typename SelfProto, typename PeerProto, typename SelfTag, typename PeerTag,
          AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Parent, typename Brand,
          typename ResourceSelf, typename ResourcePeer, typename SelfBody, typename PeerBody>
    requires CtxFitsAsyncForkedChannel<Ctx, SelfProto, PeerProto, Parent, SelfTag, PeerTag, ResourceSelf, ResourcePeer>
          && PlainSessionResource<ResourceSelf> && PlainSessionResource<ResourcePeer>
          && ChannelEndsShareAPriority<ResourceSelf, ResourcePeer>
          && detail::ForkedEndpointBody<SelfBody, SelfProto, ResourceSelf, Policy, SelfTag, Brand, Ctx>
          && detail::ForkedEndpointBody<PeerBody, PeerProto, ResourcePeer, Policy, PeerTag, Brand, Ctx>
[[nodiscard]] ::foundation::permissions::Permission<Parent, Brand>
mint_forked_async_channel(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                          ResourceSelf self_resource, ResourcePeer peer_resource, SelfBody self_body,
                          PeerBody peer_body, MintSite site = {}) noexcept {
    ::foundation::linear::lend_kept(self_body);
    ::foundation::linear::lend_kept(peer_body);
    return SessionMintDoor::fork_channel<SelfProto, PeerProto, SelfTag, PeerTag, Policy>(
        ctx, std::move(parent), std::forward<ResourceSelf>(self_resource), std::forward<ResourcePeer>(peer_resource),
        std::move(self_body), std::move(peer_body), site);
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).  The
// thread of a side calls its body with no consume.
template <typename SelfProto, typename PeerProto, typename SelfTag, typename PeerTag,
          AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Parent, typename Brand,
          typename ResourceSelf, typename ResourcePeer, typename SelfBody, typename PeerBody>
    requires CtxFitsAsyncForkedChannel<Ctx, SelfProto, PeerProto, Parent, SelfTag, PeerTag, ResourceSelf, ResourcePeer>
              && PlainSessionResource<ResourceSelf> && PlainSessionResource<ResourcePeer>
              && ChannelEndsShareAPriority<ResourceSelf, ResourcePeer>
              && (::foundation::core::LinearBody<SelfBody> || ::foundation::core::LinearBody<PeerBody>)
              && detail::ForkedEndpointCall<SelfBody, SelfProto, ResourceSelf, Policy, SelfTag, Brand, Ctx>
              && detail::ForkedEndpointCall<PeerBody, PeerProto, ResourcePeer, Policy, PeerTag, Brand, Ctx>
void mint_forked_async_channel(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                               ResourceSelf self_resource, ResourcePeer peer_resource, SelfBody self_body,
                               PeerBody peer_body, MintSite site = {}) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// Bodies that hold no linear value, with a body that stores a borrow outside
// its call, bind to this overload, so the refusal gives its reason
// (StoringBody of foundation/core/DoorGates.h).
template <typename SelfProto, typename PeerProto, typename SelfTag, typename PeerTag,
          AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Parent, typename Brand,
          typename ResourceSelf, typename ResourcePeer, typename SelfBody, typename PeerBody>
    requires CtxFitsAsyncForkedChannel<Ctx, SelfProto, PeerProto, Parent, SelfTag, PeerTag, ResourceSelf, ResourcePeer>
              && PlainSessionResource<ResourceSelf> && PlainSessionResource<ResourcePeer>
              && ChannelEndsShareAPriority<ResourceSelf, ResourcePeer>
              && ::foundation::core::ArmsHoldNoLinearValue<SelfBody, PeerBody>
              && (::foundation::core::StoringBody<SelfBody> || ::foundation::core::StoringBody<PeerBody>)
              && detail::ForkedEndpointCall<SelfBody, SelfProto, ResourceSelf, Policy, SelfTag, Brand, Ctx>
              && detail::ForkedEndpointCall<PeerBody, PeerProto, ResourcePeer, Policy, PeerTag, Brand, Ctx>
void mint_forked_async_channel(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent,
                               ResourceSelf self_resource, ResourcePeer peer_resource, SelfBody self_body,
                               PeerBody peer_body, MintSite site = {}) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// The relation of this mint: the two Resources state one capacity, and
// each side refines the dual of the other side at that capacity.  The
// relation asks for both directions because refinement keeps each exit,
// and duality does not keep that property.
template <typename SelfProto, typename PeerProto, typename ResourceSelf, typename ResourcePeer>
concept AsyncSidesAgree =
    StatesOneChannelCapacity<ResourceSelf, ResourcePeer> && SubtypeAsync<SelfProto, dual_of_t<PeerProto>, ResourceSelf>
    && SubtypeAsync<PeerProto, dual_of_t<SelfProto>, ResourcePeer>;

// The family async of the side relations (fixy/session/Admission.h).  The
// registration stands in the file of its concept, the header of
// mint_forked_async_channel.
namespace side_relations::async {

inline constexpr side_relation async_subtyping{.relation = ^^AsyncSidesAgree};

inline constexpr ::fixy::session::transition::seal relation_seal{.kind = ^^side_relation, .count = 1};

}  // namespace side_relations::async

}  // namespace fixy::session
