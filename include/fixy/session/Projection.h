#pragma once

// Projection of a global type onto one role, and association of a
// typing context with a global type.  The rules follow Pischke, Masters
// and Yoshida, "Asynchronous Global Protocols, Precisely" (arXiv
// 2505.17676, version 4): the projection of Definition 4 and the
// association of Definition 21.
//
// The projection of G onto a role p is a pair: the queue of messages
// that p sent and nobody received yet, and the local type of p.  The
// queue comes from the EnRoute nodes of G whose sender is p.
//
// A local type names the peer of each action.  The message type of a
// Send or a Recv is PeerMsg<Peer, Label, Payload>: in a Send the peer
// is the receiver, in a Recv the peer is the sender.  A multiparty local
// type that drops the peer cannot say to whom a message goes, so two
// roles that send the same label to different peers would share one
// local type.  An internal choice with several branches is a Select of
// Sends.  An external choice with several branches is an Offer that
// names its sender with Sender<Peer>.  A choice with one branch is a
// plain Send or Recv.
//
// The rule for a role that no path of G activates (P-END) is what
// makes a loop that the role never enters project to End.  The check
// asks for the active roles of the loop body, which with nearest-binder
// recursion are the active roles of every unfolding of the loop.
//
// The limit of nearest-binder recursion.  A Var of a global type binds
// the nearest Rec above it, and a Continue of a local type binds the
// nearest Loop.  No Var can name a binder farther out.  So a global type
// whose inner loop jumps back to an outer binder has no spelling here.
// Equation 7 of Tirore, Bengtson and Carbone (ITP 2023) is such a type:
// its inner loop continues the inner loop and the outer loop.  Equation 5
// loops back to an outer binder past an inner binder that binds nothing.
// Its spelling here leaves the inner binder out, and the two types have
// the same unfolding.  The limit costs expressiveness, not safety: no
// check here accepts a type that the tree cannot spell.
//
// A role that does not take part in a choice cannot see which branch
// was taken, so the projections of the branches must merge (rule
// P-merge).  This header implements the full merge inductively: two
// internal choices merge when they have the same labels, and two
// external choices merge into the union of their labels.  When the two
// operands differ in shape and one of them is a Loop, the merge unfolds
// the Loop and tries again, a bounded number of times.  Page 9 of the
// paper notes that the inductive full projection is a subrelation of the
// coinductive one.  The coinductive merge reads each type up to
// unfolding, so a merge of an unfolded Loop is one of its results too.
// So each projection that this header gives is a projection of
// Definition 4.  Some global types that the coinductive projection
// accepts are refused here, with a reason that names the limit.
//
// One queue per ordered pair of roles.  Queue elements with different
// receivers commute (Definition 1), so two queues are equivalent when,
// for each receiver, they hold the same messages in the same order.
// A model where roles share one queue is the case that makes the
// subject reduction of Honda, Yoshida and Carbone (2008) fail (Tirore,
// Bengtson and Carbone, ECOOP 2025).
//
// Association (Definition 21): a typing context associates with G when
// it holds an entry for each role of G, and for each such role its local
// type and its queue refine the projection.  The paper refines with
// precise asynchronous subtyping.  This header refines a local type with
// the synchronous relation of fixy/session/Subtype.h, and a queue with
// queue equivalence.  The synchronous relation is a subset of the
// asynchronous one, so each association this header accepts is an
// association of the paper.
//
// A PeerMsg names a label key, so each choice of a local type is keyed,
// and the relation matches its branches by label (fixy/session/Subtype.h).
// A context entry can drop labels from a Select and add labels to an
// Offer, in any order.  The handle puts the label word on the wire, and
// the binary view gives each Labelled branch its label as the label key,
// so the peer dispatches each message of the entry to the branch of the
// same label.  The
// axiom peer_message of fixy/session/Subtype.h makes a message covariant
// in its payload and exact in its peer and its label.  Refinement also
// keeps each exit of the projection, so a context entry cannot drop the
// only branch of a Select that lets a loop end.
//
// A role of the context that G does not name must have finished, which is
// the rule of Pischke and Yoshida, "Top-down = Bottom-up" (OOPSLA 2026),
// Definition 6.9.  Definition 21 does not constrain such a role, but a
// role that has not finished cannot be live with no peer.
//
// Crash-stop projection.  project_crash_t<G, Role, ReliableSet<...>> is
// the projection of Barwell, Hou, Yoshida and Zhou, "Crash-Stop Failures
// in Asynchronous Multiparty Session Types" (LMCS 21:2, 2025), Definition
// 4.3, for a set of reliable roles.  The crash branch of a transmission
// is Branch<global::CrashLabel, void, G>.  The sender's projection drops
// it, because no role sends the crash label.  The receiver's projection
// keeps it as the last branch of its Offer, so the message branches keep
// their indices in the dual (rule 6 of fixy/session/Crash.h).  A role
// that takes no part merges every branch, the crash branch too.  The
// receiver needs a crash branch when the sender is not reliable, as in
// the paper.  This header also refuses a crash branch from a reliable
// sender, which the paper projects: rule Sub-& lets no implementation
// omit that branch, and the branch can never run, so rule 5 of
// fixy/session/Crash.h refuses it at the endpoint too.
//
// The crash-stop merge does not unfold a loop.  Definition 4.3 merges
// two loops only body with body, so each projection of project_crash_t
// is a projection of Definition 4.3 (this merge refuses the loop case
// that the paper merges, which only makes it stricter).  project_t
// projects as if each role is reliable, keeps the unfolding merge, and
// refuses each crash branch.
//
// The runtime crash annotations of fixy/session/Global.h project as far
// as the paper defines them without the configuration semantics.  A
// transmission to a crashed receiver projects onto its sender as an
// internal choice without the crash branch, and onto the other roles by
// merge.  The projection onto a crashed role is refused: Definition 4.19
// gives that role the type stop and an unavailable queue, and
// fixy/session/CrashAssociation.h checks those roles on their own.  An
// en-route node keeps every branch of its transmission, so the receiver
// projects as the receiver of the transmission: the whole choice, with
// its crash branch.  Every other role projects the chosen branch alone,
// the only branch that can still run.  A node with one branch from an
// unreliable sender has no crash branch to give the receiver, and
// crash-stop projection refuses its receiver.

#include <fixy/session/Crash.h>
#include <fixy/session/Fold.h>
#include <fixy/session/Global.h>
#include <fixy/session/Protocol.h>
#include <fixy/session/Subtype.h>
#include <foundation/contracts/Armed.h>
#include <foundation/core/BuildText.h>
#include <foundation/reflect/TypeList.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::session {

// ── Local messages and queues ────────────────────────────────────────

template <typename Peer, typename Label, typename Payload>
struct PeerMsg {
    using peer = Peer;
    using label = Label;
    using payload = Payload;
};

// A message of the binary view, defined below.  The label key of a
// message names it.
template <typename Label, typename Payload>
struct Labelled;

namespace detail {

// The label key of a message is its label alone, the key of the binary
// view.  Each endpoint names the other role as the peer, so a key that
// held the peer would differ between a choice and its dual, and the two
// would put different words on one wire.  With the label alone, a
// PeerMsg choice, its dual and its stripped view put one word on the
// wire.  The peer stays exact in the payload order (the axiom
// peer_message below), so a message to another peer refines nothing.  A
// choice of the paper has one peer, so two branches that name one label
// are not well-formed, whatever their peers, as two branches of one Comm
// with the same label are not (fixy/session/Global.h).
namespace peer_message {
template <typename T>
struct label_of;
template <typename Peer, typename Label, typename Payload>
struct label_of<PeerMsg<Peer, Label, Payload>> {
    using type = Labelled<Label, void>;
};
template <typename T>
using label_of_t = typename label_of<T>::type;

// The sender of a received message signals the Offer that its keyed
// Recv stands for.
template <typename T>
struct note_of;
template <typename Peer, typename Label, typename Payload>
struct note_of<PeerMsg<Peer, Label, Payload>> {
    using type = Sender<Peer>;
};
template <typename T>
using note_of_t = typename note_of<T>::type;
}  // namespace peer_message

}  // namespace detail

// The family of the messages of a local type (fixy/session/Registry.h).
namespace combinators::mpst {

// The members that stand for the peer, the label and the payload.
inline constexpr const char* peer_message_members[] = {"peer", "label", "payload"};

// A keyed Recv of a message from Peer is the Offer that Peer signals, so
// it takes the note Sender<Peer>, as the projection writes that Offer.  A
// message is its label word and then its payload, so the payload walk
// reads the payload as a member of the message, and the row of a message
// is the row of its payload.
inline constexpr ::fixy::session::transition::payload_rule peer_message{
    .shape = ^^PeerMsg,
    .label_key = ^^detail::peer_message::label_of_t,
    .input_note = ^^detail::peer_message::note_of_t,
    .role = ::fixy::session::transition::payload_role::message,
    .value_argument = 2,
    .peer_argument = 0,
    .row_arguments = std::uint64_t{1} << 2,
    .member_names = {peer_message_members, 3}};

inline constexpr ::fixy::session::transition::seal payload_rule_seal{
    .kind = ^^::fixy::session::transition::payload_rule, .count = 1};

}  // namespace combinators::mpst

// A message is below another message when the peers are the same, the
// labels are the same, and the payload is below in the payload order.
// Bit 2 marks the position of Payload.
namespace payload_axioms::mpst {

inline constexpr ::fixy::session::transition::subsort_axiom peer_message{.congruence = ^^PeerMsg, .covariant = 0b100};

inline constexpr ::fixy::session::transition::seal axiom_seal{.kind = ^^::fixy::session::transition::subsort_axiom,
                                                              .count = 1};

}  // namespace payload_axioms::mpst

// One element of an outgoing queue: a message to To.
template <typename To, typename Label, typename Payload>
struct Queued {
    using to = To;
    using label = Label;
    using payload = Payload;
};

template <typename... Ms>
struct OutQueue {
    static constexpr std::size_t size = sizeof...(Ms);
};

// The projection of a global type onto one role.
template <typename Queue, typename Local>
struct Projected {
    using queue = Queue;
    using local = Local;
};

// A projection that does not exist.  Reason names the rule that refused.
template <typename Reason>
struct NotProjectable {
    using reason = Reason;
};

namespace projection_failure {
struct QueueDiffersAcrossBranches {};
struct MergeShapeMismatch {};
struct MergeLabelSetMismatch {};
struct MergePayloadMismatch {};
struct MergeUnfoldLimit {};
struct EnRouteUnderRecursion {};
struct LoopWithoutAction {};
struct MissingCrashBranch {};
struct CrashBranchFromReliableSender {};
struct ProjectionOntoCrashedRole {};
struct EnRouteFromUnreliableSender {};
}  // namespace projection_failure

// The reliable set of project_t: every role is reliable, so no receiver
// needs a crash branch and none may have one.
struct EveryRoleReliable {};

template <typename T>
struct is_projection_failure : std::false_type {};
template <typename Reason>
struct is_projection_failure<NotProjectable<Reason>> : std::true_type {};

template <typename T>
inline constexpr bool is_projection_failure_v = is_projection_failure<T>::value;

// How many times one merge path can unfold a Loop before it gives up.
inline constexpr int projection_unfold_limit = 4;

namespace detail::proj {

namespace g = ::fixy::session::global;

template <typename Reliable, typename Role>
inline constexpr bool is_reliable_role_v = false;
template <typename Role>
inline constexpr bool is_reliable_role_v<EveryRoleReliable, Role> = true;
template <typename... Rs, typename Role>
inline constexpr bool is_reliable_role_v<ReliableSet<Rs...>, Role> = ::foundation::reflect::OccursIn<Role, Rs...>;

// How many times one merge path can unfold a Loop: projection_unfold_limit
// for a crash-free projection.  The crash-stop merge unfolds none, which
// keeps it inside Definition 4.3 of the paper.
template <typename Reliable>
inline constexpr int merge_fuel_v = std::is_same_v<Reliable, EveryRoleReliable> ? projection_unfold_limit : 0;

// ── Queues ───────────────────────────────────────────────────────────

template <typename Q, typename M>
struct queue_prepend;
template <typename... Ms, typename M>
struct queue_prepend<OutQueue<Ms...>, M> {
    using type = OutQueue<M, Ms...>;
};

// The messages of Q whose receiver is D, in order.
template <typename Q, typename D>
struct queue_for;
template <typename... Ms, typename D>
struct queue_for<OutQueue<Ms...>, D> {
    using type = ::foundation::reflect::list_concat_t<
        OutQueue, std::conditional_t<std::is_same_v<typename Ms::to, D>, OutQueue<Ms>, OutQueue<>>...>;
};

template <typename Q>
struct queue_receivers;
template <typename... Ms>
struct queue_receivers<OutQueue<Ms...>> {
    using type = typename g::detail::role_union_all<g::Roles<typename Ms::to>...>::type;
};

template <typename Q1, typename Q2, typename Receivers>
struct queue_match;
template <typename Q1, typename Q2, typename... Ds>
struct queue_match<Q1, Q2, g::Roles<Ds...>>
    : std::bool_constant<(std::is_same_v<typename queue_for<Q1, Ds>::type, typename queue_for<Q2, Ds>::type> && ...)> {
};

}  // namespace detail::proj

// True when Q1 and Q2 hold, for each receiver, the same messages in the
// same order (Definition 1).
template <typename Q1, typename Q2>
inline constexpr bool queues_equivalent_v = detail::proj::queue_match<
    Q1, Q2,
    typename detail::proj::g::detail::role_union<typename detail::proj::queue_receivers<Q1>::type,
                                                 typename detail::proj::queue_receivers<Q2>::type>::type>::value;

namespace detail::proj {

// ── Choice view ──────────────────────────────────────────────────────
//
// The merge reads a local type as a side (internal or external), a
// peer, and a list of branches, and it writes the result back in the
// canonical form: one branch is a Send or a Recv, several branches are
// a Select or an Offer.  A keyed Send or Recv is the choice of its one
// branch (fixy/session/Protocol.h), so the view reads a Select of one
// branch and a Send as one choice, and the handle sends one label word
// for either spelling.

template <typename L, typename P, typename K>
struct Br {
    using label = L;
    using payload = P;
    using next = K;
};

template <typename... Brs>
struct BL {
    static constexpr std::size_t size = sizeof...(Brs);
};

enum class Side : std::uint8_t {
    Neither,
    Internal,
    External,
};

template <typename T>
struct view {
    static constexpr Side side = Side::Neither;
    using peer = void;
    using branches = BL<>;
};
template <typename Q, typename L, typename P, typename K>
struct view<Send<PeerMsg<Q, L, P>, K>> {
    static constexpr Side side = Side::Internal;
    using peer = Q;
    using branches = BL<Br<L, P, K>>;
};
template <typename Q, typename L, typename P, typename K>
struct view<Recv<PeerMsg<Q, L, P>, K>> {
    static constexpr Side side = Side::External;
    using peer = Q;
    using branches = BL<Br<L, P, K>>;
};
template <typename... Qs, typename... Ls, typename... Ps, typename... Ks>
struct view<Select<Send<PeerMsg<Qs, Ls, Ps>, Ks>...>> {
    static constexpr bool one_peer = sizeof...(Qs) > 0 && (std::is_same_v<Qs, Qs...[0]> && ...);
    static constexpr Side side = one_peer ? Side::Internal : Side::Neither;
    using peer = std::conditional_t<one_peer, Qs...[0], void>;
    using branches = BL<Br<Ls, Ps, Ks>...>;
};
template <typename Q, typename... Qs, typename... Ls, typename... Ps, typename... Ks>
struct view<Offer<Sender<Q>, Recv<PeerMsg<Qs, Ls, Ps>, Ks>...>> {
    static constexpr bool one_peer = sizeof...(Qs) > 0 && (std::is_same_v<Qs, Q> && ...);
    static constexpr Side side = one_peer ? Side::External : Side::Neither;
    using peer = Q;
    using branches = BL<Br<Ls, Ps, Ks>...>;
};

template <Side S, typename Peer, typename Branches>
struct rebuild;
template <typename Peer, typename L, typename P, typename K>
struct rebuild<Side::Internal, Peer, BL<Br<L, P, K>>> {
    using type = Send<PeerMsg<Peer, L, P>, K>;
};
template <typename Peer, typename... Brs>
struct rebuild<Side::Internal, Peer, BL<Brs...>> {
    using type = Select<Send<PeerMsg<Peer, typename Brs::label, typename Brs::payload>, typename Brs::next>...>;
};
template <typename Peer, typename L, typename P, typename K>
struct rebuild<Side::External, Peer, BL<Br<L, P, K>>> {
    using type = Recv<PeerMsg<Peer, L, P>, K>;
};
template <typename B>
inline constexpr bool is_crash_br_v = std::is_same_v<typename B::label, g::CrashLabel>;

// The message branches of a list, then its crash branches.
template <typename List>
struct crash_last;
template <typename... Brs>
struct crash_last<BL<Brs...>> {
    using type = ::foundation::reflect::list_concat_t<BL, std::conditional_t<is_crash_br_v<Brs>, BL<>, BL<Brs>>...,
                                                      std::conditional_t<is_crash_br_v<Brs>, BL<Brs>, BL<>>...>;
};

template <typename List>
struct without_crash;
template <typename... Brs>
struct without_crash<BL<Brs...>> {
    using type = ::foundation::reflect::list_concat_t<BL, std::conditional_t<is_crash_br_v<Brs>, BL<>, BL<Brs>>...>;
};

template <typename Peer, typename List>
struct rebuild_offer;
template <typename Peer, typename... Brs>
struct rebuild_offer<Peer, BL<Brs...>> {
    using type =
        Offer<Sender<Peer>, Recv<PeerMsg<Peer, typename Brs::label, typename Brs::payload>, typename Brs::next>...>;
};

// A crash branch comes last, so the message branches keep their indices
// in the dual (rule 6 of fixy/session/Crash.h).
template <typename Peer, typename... Brs>
struct rebuild<Side::External, Peer, BL<Brs...>> : rebuild_offer<Peer, typename crash_last<BL<Brs...>>::type> {};

// The branch of List whose label is L, or void.
template <typename L, typename List>
struct find_label {
    using type = void;
};
template <typename L, typename First, typename... Rest>
struct find_label<L, BL<First, Rest...>> {
    using type =
        std::conditional_t<std::is_same_v<L, typename First::label>, First, typename find_label<L, BL<Rest...>>::type>;
};

template <typename... Ts>
struct first_failure {
    using type = void;
};
template <typename T, typename... Rest>
struct first_failure<T, Rest...> {
    using type = std::conditional_t<is_projection_failure_v<T>, T, typename first_failure<Rest...>::type>;
};

// ── Loop unfolding ───────────────────────────────────────────────────
//
// unfold replaces each Continue that the Loop binds with the Loop itself,
// through the unfold of the registry (unfold_of of fixy/session/Fold.h).
// A nested Loop binds its own Continue, so the walk stops there.  The
// replacement is closed, because a Continue always binds to the nearest
// Loop, so no capture can occur.  Each other node is its own unfold.

// A Loop node that the projection built.  is_loop_v also admits a
// VendorPinned wrapper, which a projection never produces.
template <typename T>
inline constexpr bool is_loop_node_v = false;
template <typename B>
inline constexpr bool is_loop_node_v<Loop<B>> = true;

template <typename T>
struct unfold {
    using type = typename[: ::fixy::session::transition::unfold_of(::fixy::session::detail::protocol_registry, ^^T):];
};

// ── Merge ────────────────────────────────────────────────────────────

template <typename A, typename B, int Fuel>
struct merge2;

template <typename A, typename List, int Fuel>
consteval auto merge_external_branch() {
    using partner = typename find_label<typename A::label, List>::type;
    if constexpr (std::is_void_v<partner>) {
        return std::type_identity<A>{};
    } else if constexpr (!std::is_same_v<typename A::payload, typename partner::payload>) {
        return std::type_identity<NotProjectable<projection_failure::MergePayloadMismatch>>{};
    } else {
        using next = typename merge2<typename A::next, typename partner::next, Fuel>::type;
        if constexpr (is_projection_failure_v<next>) {
            return std::type_identity<next>{};
        } else {
            return std::type_identity<Br<typename A::label, typename A::payload, next>>{};
        }
    }
}

template <typename A, typename List, int Fuel>
consteval auto merge_internal_branch() {
    using partner = typename find_label<typename A::label, List>::type;
    if constexpr (std::is_void_v<partner>) {
        return std::type_identity<NotProjectable<projection_failure::MergeLabelSetMismatch>>{};
    } else if constexpr (!std::is_same_v<typename A::payload, typename partner::payload>) {
        return std::type_identity<NotProjectable<projection_failure::MergePayloadMismatch>>{};
    } else {
        using next = typename merge2<typename A::next, typename partner::next, Fuel>::type;
        if constexpr (is_projection_failure_v<next>) {
            return std::type_identity<next>{};
        } else {
            return std::type_identity<Br<typename A::label, typename A::payload, next>>{};
        }
    }
}

// Two internal choices to the same peer merge when they offer the same
// labels (rule merge-internal).
template <typename Peer, int Fuel, typename... As, typename... Bs>
consteval auto merge_internal(BL<As...>, BL<Bs...>) {
    if constexpr (sizeof...(As) != sizeof...(Bs)) {
        return std::type_identity<NotProjectable<projection_failure::MergeLabelSetMismatch>>{};
    } else {
        using failure =
            typename first_failure<typename decltype(merge_internal_branch<As, BL<Bs...>, Fuel>())::type...>::type;
        if constexpr (!std::is_void_v<failure>) {
            return std::type_identity<failure>{};
        } else {
            return std::type_identity<
                typename rebuild<Side::Internal, Peer,
                                 BL<typename decltype(merge_internal_branch<As, BL<Bs...>, Fuel>())::type...>>::type>{};
        }
    }
}

// Two external choices from the same peer merge into the union of their
// labels (rule merge-external).
template <typename Peer, int Fuel, typename... As, typename... Bs>
consteval auto merge_external(BL<As...>, BL<Bs...>) {
    using failure =
        typename first_failure<typename decltype(merge_external_branch<As, BL<Bs...>, Fuel>())::type...>::type;
    if constexpr (!std::is_void_v<failure>) {
        return std::type_identity<failure>{};
    } else {
        using merged = BL<typename decltype(merge_external_branch<As, BL<Bs...>, Fuel>())::type...>;
        using extra = ::foundation::reflect::list_concat_t<
            BL, std::conditional_t<std::is_void_v<typename find_label<typename Bs::label, BL<As...>>::type>, BL<Bs>,
                                   BL<>>...>;
        return std::type_identity<
            typename rebuild<Side::External, Peer, ::foundation::reflect::list_concat_t<BL, merged, extra>>::type>{};
    }
}

template <typename A, typename B, int Fuel>
consteval auto merge_select() {
    if constexpr (is_projection_failure_v<A>) {
        return std::type_identity<A>{};
    } else if constexpr (is_projection_failure_v<B>) {
        return std::type_identity<B>{};
    } else if constexpr (std::is_same_v<A, B>) {
        return std::type_identity<A>{};
    } else if constexpr (is_loop_node_v<A> || is_loop_node_v<B>) {
        if constexpr (Fuel <= 0) {
            return std::type_identity<NotProjectable<projection_failure::MergeUnfoldLimit>>{};
        } else {
            return std::type_identity<
                typename merge2<typename unfold<A>::type, typename unfold<B>::type, Fuel - 1>::type>{};
        }
    } else if constexpr (view<A>::side == Side::Internal && view<B>::side == Side::Internal
                         && std::is_same_v<typename view<A>::peer, typename view<B>::peer>) {
        return merge_internal<typename view<A>::peer, Fuel>(typename view<A>::branches{}, typename view<B>::branches{});
    } else if constexpr (view<A>::side == Side::External && view<B>::side == Side::External
                         && std::is_same_v<typename view<A>::peer, typename view<B>::peer>) {
        return merge_external<typename view<A>::peer, Fuel>(typename view<A>::branches{}, typename view<B>::branches{});
    } else {
        return std::type_identity<NotProjectable<projection_failure::MergeShapeMismatch>>{};
    }
}

template <typename A, typename B, int Fuel>
struct merge2 {
    using type = typename decltype(merge_select<A, B, Fuel>())::type;
};

template <int Fuel, typename... Ts>
struct merge_all;
template <int Fuel, typename T>
struct merge_all<Fuel, T> {
    using type = T;
};
template <int Fuel, typename T1, typename T2, typename... Rest>
struct merge_all<Fuel, T1, T2, Rest...> : merge_all<Fuel, typename merge2<T1, T2, Fuel>::type, Rest...> {};

// ── Projection walk ──────────────────────────────────────────────────

template <typename G, typename R, typename Reliable>
struct proj_walk;

// A looping Rec refuses an en-route node whose sender is live.  That node
// is a message in flight, a state that occurs one time, and an unfolding
// of the loop must not make it again.  The crash pseudo-message of a
// crashed sender, EnRouteChoice<Crashed<P>, ...>, is admitted: removal of
// P puts it under the Rec by definition, (mu t.G) without p is
// mu t.(G without p) (Definition 4.10 of the crash-stop paper), so it
// recurs at each unfolding, and Definition 4.3 projects it at any depth.
// The Crashed marker of the sender decides, not the label.  Removal keeps
// each binder where it was, so the pseudo-message loops back to the Rec
// that the transmission it replaces looped back to.  The limit of
// nearest-binder recursion, stated at the head of this header, is then
// the same for the state after a crash as for the type before it.
template <typename B, typename R, typename Reliable>
consteval auto proj_rec() {
    if constexpr (!g::holds_free_var_v<B>) {
        // A Rec whose body never loops back is its body.
        return std::type_identity<typename proj_walk<B, R, Reliable>::type>{};
    } else if constexpr (g::holds_live_en_route_v<B>) {
        return std::type_identity<NotProjectable<projection_failure::EnRouteUnderRecursion>>{};
    } else if constexpr (!g::role_in_v<R, g::active_roles_t<B>>) {
        // P-END: no unfolding of the loop activates R.
        return std::type_identity<Projected<OutQueue<>, End>>{};
    } else {
        using inner = typename proj_walk<B, R, Reliable>::type;
        if constexpr (is_projection_failure_v<inner>) {
            return std::type_identity<inner>{};
        } else if constexpr (std::is_same_v<typename inner::local, Continue>) {
            return std::type_identity<NotProjectable<projection_failure::LoopWithoutAction>>{};
        } else {
            return std::type_identity<Projected<typename inner::queue, Loop<typename inner::local>>>{};
        }
    }
}

template <typename Result, typename First>
inline constexpr bool queue_agrees_v = queues_equivalent_v<typename Result::queue, typename First::queue>;

// ToCrashed: the receiver has crashed, so its projection is refused and
// the sender's messages are lost (rule [GR-crash-m] of Figure 7).
template <typename From, typename To, bool ToCrashed, typename R, typename Reliable, typename... Ls, typename... Ps,
          typename... Cs>
consteval auto proj_comm(BL<Br<Ls, Ps, Cs>...>) {
    using failure = typename first_failure<typename proj_walk<Cs, R, Reliable>::type...>::type;
    constexpr bool has_crash_branch = (std::is_same_v<Ls, g::CrashLabel> || ...);
    if constexpr (ToCrashed && std::is_same_v<R, To>) {
        return std::type_identity<NotProjectable<projection_failure::ProjectionOntoCrashedRole>>{};
    } else if constexpr (!std::is_void_v<failure>) {
        return std::type_identity<failure>{};
    } else {
        using projected = BL<Br<Ls, Ps, typename proj_walk<Cs, R, Reliable>::type::local>...>;
        using first = typename proj_walk<Cs...[0], R, Reliable>::type;
        if constexpr (!(queue_agrees_v<typename proj_walk<Cs, R, Reliable>::type, first> && ...)) {
            return std::type_identity<NotProjectable<projection_failure::QueueDiffersAcrossBranches>>{};
        } else if constexpr (std::is_same_v<R, From>) {
            // No role sends the crash label.  One message branch is a keyed
            // Send, which puts its label word on the wire as a Select does,
            // so the receiver still tells the message from the crash.
            return std::type_identity<
                Projected<typename first::queue,
                          typename rebuild<Side::Internal, To, typename without_crash<projected>::type>::type>>{};
        } else if constexpr (std::is_same_v<R, To>) {
            if constexpr (!is_reliable_role_v<Reliable, From> && !has_crash_branch) {
                return std::type_identity<NotProjectable<projection_failure::MissingCrashBranch>>{};
            } else if constexpr (is_reliable_role_v<Reliable, From> && has_crash_branch) {
                return std::type_identity<NotProjectable<projection_failure::CrashBranchFromReliableSender>>{};
            } else {
                return std::type_identity<
                    Projected<typename first::queue, typename rebuild<Side::External, From, projected>::type>>{};
            }
        } else {
            using merged =
                typename merge_all<merge_fuel_v<Reliable>, typename proj_walk<Cs, R, Reliable>::type::local...>::type;
            if constexpr (is_projection_failure_v<merged>) {
                return std::type_identity<merged>{};
            } else {
                return std::type_identity<Projected<typename first::queue, merged>>{};
            }
        }
    }
}

// The projection of an en-route node p ⇝ q : j {m_i(B_i).G_i} (Definition
// 4.3 of the crash-stop paper).  The receiver has not received, so it
// projects as the receiver of a transmission: the whole choice, with the
// crash branch last.  Only the chosen branch is live after the send
// (fixy/session/Global.h), so every other role projects branch j alone:
// the sender with the message at the head of its queue, and each third
// role as in the en-route node of Pischke, Masters and Yoshida.  The
// paper merges every branch for a third role.  A third role's type from
// before the send is that merge, and the merge refines each of its
// branches, so association still holds for it.  FromCrashed: the sender
// crashed after it sent the message.
template <typename From, typename To, bool FromCrashed, typename Chosen, typename R, typename Reliable, typename... Ls,
          typename... Ps, typename... Cs>
consteval auto proj_en_route(BL<Br<Ls, Ps, Cs>...>) {
    using chosen = typename proj_walk<typename g::detail::continuation_of<Chosen, g::Branch<Ls, Ps, Cs>...>::type, R,
                                      Reliable>::type;
    constexpr bool has_crash_branch = (std::is_same_v<Ls, g::CrashLabel> || ...);
    if constexpr (FromCrashed && std::is_same_v<R, From>) {
        return std::type_identity<NotProjectable<projection_failure::ProjectionOntoCrashedRole>>{};
    } else if constexpr (std::is_same_v<R, To>) {
        using failure = typename first_failure<typename proj_walk<Cs, R, Reliable>::type...>::type;
        if constexpr (!is_reliable_role_v<Reliable, From> && !has_crash_branch) {
            return std::type_identity<NotProjectable<projection_failure::EnRouteFromUnreliableSender>>{};
        } else if constexpr (!std::is_void_v<failure>) {
            return std::type_identity<failure>{};
        } else if constexpr (is_reliable_role_v<Reliable, From> && has_crash_branch) {
            return std::type_identity<NotProjectable<projection_failure::CrashBranchFromReliableSender>>{};
        } else {
            return std::type_identity<Projected<
                typename chosen::queue,
                typename rebuild<Side::External, From,
                                 BL<Br<Ls, Ps, typename proj_walk<Cs, R, Reliable>::type::local>...>>::type>>{};
        }
    } else if constexpr (is_projection_failure_v<chosen>) {
        return std::type_identity<chosen>{};
    } else if constexpr (std::is_same_v<R, From>) {
        using payload = typename g::detail::payload_of<Chosen, g::Branch<Ls, Ps, Cs>...>::type;
        return std::type_identity<
            Projected<typename queue_prepend<typename chosen::queue, Queued<To, Chosen, payload>>::type,
                      typename chosen::local>>{};
    } else {
        return std::type_identity<chosen>{};
    }
}

template <typename R, typename Reliable>
struct proj_walk<g::End, R, Reliable> {
    using type = Projected<OutQueue<>, End>;
};
template <typename R, typename Reliable>
struct proj_walk<g::Var, R, Reliable> {
    using type = Projected<OutQueue<>, Continue>;
};
template <typename B, typename R, typename Reliable>
struct proj_walk<g::Rec<B>, R, Reliable> {
    using type = typename decltype(proj_rec<B, R, Reliable>())::type;
};
template <typename From, typename To, typename... Ls, typename... Ps, typename... Cs, typename R, typename Reliable>
    requires(!g::detail::is_crashed_v<To>)
struct proj_walk<g::Comm<From, To, g::Branch<Ls, Ps, Cs>...>, R, Reliable> {
    using type = typename decltype(proj_comm<From, To, false, R, Reliable>(BL<Br<Ls, Ps, Cs>...>{}))::type;
};
template <typename From, typename To, typename Chosen, typename... Ls, typename... Ps, typename... Cs, typename R,
          typename Reliable>
    requires(!g::detail::is_crashed_v<From>)
struct proj_walk<g::EnRouteChoice<From, To, Chosen, g::Branch<Ls, Ps, Cs>...>, R, Reliable> {
    using type = typename decltype(proj_en_route<From, To, false, Chosen, R, Reliable>(BL<Br<Ls, Ps, Cs>...>{}))::type;
};
template <typename From, typename To, typename... Ls, typename... Ps, typename... Cs, typename R, typename Reliable>
struct proj_walk<g::Comm<From, g::Crashed<To>, g::Branch<Ls, Ps, Cs>...>, R, Reliable> {
    using type = typename decltype(proj_comm<From, To, true, R, Reliable>(BL<Br<Ls, Ps, Cs>...>{}))::type;
};
template <typename From, typename To, typename Chosen, typename... Ls, typename... Ps, typename... Cs, typename R,
          typename Reliable>
struct proj_walk<g::EnRouteChoice<g::Crashed<From>, To, Chosen, g::Branch<Ls, Ps, Cs>...>, R, Reliable> {
    using type = typename decltype(proj_en_route<From, To, true, Chosen, R, Reliable>(BL<Br<Ls, Ps, Cs>...>{}))::type;
};

// The kept answer of each node type of G comes first.  Only a G that has
// a node whose members lie walks the tree again, to name the first such
// node.
template <typename G, typename R, typename Reliable>
consteval auto project_under() {
    constexpr std::meta::info disagreeing =
        std::meta::extract<bool>(std::meta::substitute(^^g::detail::GlobalMembersAgreeBelow, {^^G}))
            ? std::meta::info{}
            : ::fixy::session::transition::first_disagreeing_node(&g::detail::global_node_members, ^^G);
    // The assertion stands in the arm of its failure, because the compiler
    // evaluates the message of an assertion that holds too, and the text holds
    // the printed name of a node.
    if constexpr (disagreeing != std::meta::info{}) {
        static_assert(disagreeing == std::meta::info{},
                      ::foundation::core::build_message<G>(::fixy::session::transition::disagreeing_message(
                          "fixy::session::diagnostic [Projection_Specialized_Global_Node]: ", disagreeing)));
        return std::type_identity<void>{};
    } else if constexpr (g::role_in_v<R, g::crashed_roles_t<G>>) {
        return std::type_identity<NotProjectable<projection_failure::ProjectionOntoCrashedRole>>{};
    } else {
        return std::type_identity<typename proj_walk<G, R, Reliable>::type>{};
    }
}

}  // namespace detail::proj

// The projection of G onto R: a Projected<Queue, Local>, or a
// NotProjectable<Reason>.  G must be well-formed.  Every role counts as
// reliable, so a crash branch is refused.
template <typename G, typename R>
    requires global::is_global_well_formed_v<G>
using project_t = typename decltype(detail::proj::project_under<G, R, EveryRoleReliable>())::type;

template <typename G, typename R>
    requires global::is_global_well_formed_v<G>
inline constexpr bool projects_v = !is_projection_failure_v<project_t<G, R>>;

// The crash-stop projection of G onto R for the roles in Reliable
// (Definition 4.3 of the crash-stop paper).
template <typename G, typename R, typename Reliable>
    requires global::is_global_well_formed_v<G> && is_reliable_set<Reliable>::value
using project_crash_t = typename decltype(detail::proj::project_under<G, R, Reliable>())::type;

template <typename G, typename R, typename Reliable>
    requires global::is_global_well_formed_v<G> && is_reliable_set<Reliable>::value
inline constexpr bool projects_crash_v = !is_projection_failure_v<project_crash_t<G, R, Reliable>>;

// The projection gate.  Reliable is EveryRoleReliable for project_t and
// a ReliableSet for the crash-stop projection.
template <typename G, typename R, typename Reliable = EveryRoleReliable>
consteval void ensure_projectable() noexcept {
    global::ensure_global_well_formed<G>();
    if constexpr (global::is_global_well_formed_v<G>) {
        using P = typename decltype(detail::proj::project_under<G, R, Reliable>())::type;
        if constexpr (is_projection_failure_v<P>) {
            using reason = typename P::reason;
            if constexpr (std::is_same_v<reason, projection_failure::MergeShapeMismatch>) {
                static_assert(false,
                              "fixy::session::diagnostic [Projection_Merge_Shape_Mismatch]: a role that does not "
                              "take part in a choice sees continuations of different shape in the branches (for "
                              "example a send in one branch and End in another, or two different peers).  The role "
                              "cannot tell the branches apart, so no single local type fits.  Tell the role which "
                              "branch was taken with a message in each branch.");
            } else if constexpr (std::is_same_v<reason, projection_failure::MergeLabelSetMismatch>) {
                static_assert(false,
                              "fixy::session::diagnostic [Projection_Merge_Label_Set_Mismatch]: a role that does "
                              "not take part in a choice must send different labels in different branches.  A "
                              "sender cannot select on a choice it did not see.  Tell the role which branch was "
                              "taken before it sends.");
            } else if constexpr (std::is_same_v<reason, projection_failure::MergePayloadMismatch>) {
                static_assert(false,
                              "fixy::session::diagnostic [Projection_Merge_Payload_Mismatch]: two branches carry "
                              "the same label with different payload types to a role that does not see the choice.  "
                              "Use one payload type for one label, or use two labels.");
            } else if constexpr (std::is_same_v<reason, projection_failure::MergeUnfoldLimit>) {
                static_assert(false,
                              "fixy::session::diagnostic [Projection_Merge_Unfold_Limit]: the merge unfolded a loop "
                              "projection_unfold_limit times without a match.  The coinductive projection can "
                              "accept such a protocol, but this inductive merge does not.  Restructure the loop so "
                              "that the branches meet sooner.");
            } else if constexpr (std::is_same_v<reason, projection_failure::QueueDiffersAcrossBranches>) {
                static_assert(false,
                              "fixy::session::diagnostic [Projection_Queue_Differs_Across_Branches]: the role has "
                              "different messages en route in different branches of one choice.  Its queue must be "
                              "the same whichever branch was taken.");
            } else if constexpr (std::is_same_v<reason, projection_failure::EnRouteUnderRecursion>) {
                static_assert(false,
                              "fixy::session::diagnostic [Projection_EnRoute_Under_Recursion]: an EnRoute node sits "
                              "inside a Rec that loops.  Each iteration would add a message, so the queue has no "
                              "fixed contents.");
            } else if constexpr (std::is_same_v<reason, projection_failure::LoopWithoutAction>) {
                static_assert(false,
                              "fixy::session::diagnostic [Projection_Loop_Without_Action]: the projection of a loop "
                              "body is only a loop-back, so the role would loop for ever without an action.");
            } else if constexpr (std::is_same_v<reason, projection_failure::MissingCrashBranch>) {
                static_assert(false,
                              "fixy::session::diagnostic [Projection_Missing_Crash_Branch]: the role receives from a "
                              "sender that is not reliable, and the transmission has no crash branch.  If the sender "
                              "crashes, the role waits for ever (Definition 4.3 of the crash-stop paper).  Add "
                              "Branch<global::CrashLabel, void, Cont>, or name the sender in the reliable set.");
            } else if constexpr (std::is_same_v<reason, projection_failure::CrashBranchFromReliableSender>) {
                static_assert(false,
                              "fixy::session::diagnostic [Projection_Crash_Branch_From_Reliable_Sender]: the "
                              "transmission has a crash branch, and its sender is reliable.  The branch can never run, "
                              "and rule Sub-& lets no implementation omit it.  Remove the branch, or remove the sender "
                              "from the reliable set.  project_t counts every role as reliable.");
            } else if constexpr (std::is_same_v<reason, projection_failure::ProjectionOntoCrashedRole>) {
                static_assert(false,
                              "fixy::session::diagnostic [Projection_Onto_Crashed_Role]: the role carries the crash "
                              "annotation.  A crashed role has the type stop, not a projection.");
            } else if constexpr (std::is_same_v<reason, projection_failure::EnRouteFromUnreliableSender>) {
                static_assert(false,
                              "fixy::session::diagnostic [Projection_EnRoute_From_Unreliable_Sender]: the role is the "
                              "receiver of an en-route message from a role that is not reliable.  Its type is the "
                              "whole choice with the crash branch, and an EnRoute node keeps only the chosen branch.");
            } else {
                static_assert(false,
                              "fixy::session::diagnostic [Projection_Refused]: the projection refused for a reason "
                              "this gate does not name.");
            }
        }
    }
}

template <typename G, typename R, typename Reliable>
consteval void ensure_crash_projectable() noexcept {
    if constexpr (!is_reliable_set<Reliable>::value) {
        static_assert(false, "fixy::session::diagnostic [Projection_Reliable_Set_Malformed]: the set of reliable roles "
                             "must be a ReliableSet<Roles...>.");
    } else {
        ensure_projectable<G, R, Reliable>();
    }
}

// ── Typing contexts and association ──────────────────────────────────

template <typename Role, typename Queue, typename Local>
struct RoleState {
    using role = Role;
    using queue = Queue;
    using local = Local;
};

template <typename... States>
struct TypingContext {
    static constexpr std::size_t size = sizeof...(States);
};

namespace detail::proj {

template <typename G, typename... Rs>
consteval auto context_select(g::Roles<Rs...>) {
    using failure = typename first_failure<project_t<G, Rs>...>::type;
    if constexpr (!std::is_void_v<failure>) {
        return std::type_identity<failure>{};
    } else {
        return std::type_identity<
            TypingContext<RoleState<Rs, typename project_t<G, Rs>::queue, typename project_t<G, Rs>::local>...>>{};
    }
}

template <typename Q>
inline constexpr bool is_queue_shape_v = false;
template <typename... Tos, typename... Ls, typename... Ps>
inline constexpr bool is_queue_shape_v<OutQueue<Queued<Tos, Ls, Ps>...>> = true;

template <typename Domain, typename RL>
struct is_each_role_in_domain : std::false_type {};
template <typename Domain, typename... Rs>
struct is_each_role_in_domain<Domain, g::Roles<Rs...>> : std::bool_constant<(g::role_in_v<Rs, Domain> && ...)> {};

enum class AssociationFault : std::uint8_t {
    None,
    NotBalancedPlus,
    NotAContext,
    DuplicateRole,
    MissingRole,
    ExtraRoleNotTerminated,
    RoleNotProjectable,
    QueueMismatch,
    LocalMismatch,
};

template <typename State, typename G>
consteval AssociationFault state_fault() {
    if constexpr (!g::role_in_v<typename State::role, g::roles_t<G>>) {
        // A role outside G has finished (Pischke and Yoshida, "Top-down
        // = Bottom-up", Definition 6.9): an empty queue and End.
        if constexpr (std::is_same_v<typename State::queue, OutQueue<>> && std::is_same_v<typename State::local, End>) {
            return AssociationFault::None;
        } else {
            return AssociationFault::ExtraRoleNotTerminated;
        }
    } else {
        using P = project_t<G, typename State::role>;
        if constexpr (is_projection_failure_v<P>) {
            return AssociationFault::RoleNotProjectable;
        } else if constexpr (!queues_equivalent_v<typename State::queue, typename P::queue>) {
            return AssociationFault::QueueMismatch;
        } else if constexpr (!is_subtype_sync_v<typename State::local, typename P::local>) {
            return AssociationFault::LocalMismatch;
        } else {
            return AssociationFault::None;
        }
    }
}

template <typename Ctx, typename G>
struct association_walk {
    static constexpr AssociationFault value =
        g::is_balanced_plus_v<G> ? AssociationFault::NotAContext : AssociationFault::NotBalancedPlus;
};
template <typename... Rs, typename... Qs, typename... Ts, typename G>
struct association_walk<TypingContext<RoleState<Rs, Qs, Ts>...>, G> {
    static consteval AssociationFault compute() {
        using domain = typename g::detail::role_union_all<g::Roles<Rs>...>::type;
        if constexpr (!g::is_balanced_plus_v<G>) {
            // Definition 21 is stated for well-formed global types, and
            // the paper's well-formed types are balanced+ (Definition
            // 17).  The projected context of equation (49) matches its
            // projection exactly and is still unsafe.
            return AssociationFault::NotBalancedPlus;
        } else if constexpr (!(is_queue_shape_v<Qs> && ...)) {
            return AssociationFault::NotAContext;
        } else if constexpr (domain::size != sizeof...(Rs)) {
            return AssociationFault::DuplicateRole;
        } else if constexpr (!is_each_role_in_domain<domain, g::roles_t<G>>::value) {
            return AssociationFault::MissingRole;
        } else {
            AssociationFault fault = AssociationFault::None;
            ((fault = fault == AssociationFault::None ? state_fault<RoleState<Rs, Qs, Ts>, G>() : fault), ...);
            return fault;
        }
    }
    static constexpr AssociationFault value = compute();
};

}  // namespace detail::proj

// The typing context that projects G onto each of its roles, or the
// first projection failure.
template <typename G>
    requires global::is_global_well_formed_v<G>
using projected_context_t = typename decltype(detail::proj::context_select<G>(global::roles_t<G>{}))::type;

// Definition 21 of the paper, with the synchronous relation in place of
// precise asynchronous subtyping.  The context holds each role of G once.
// A role of the context that G does not name must have finished.  G must
// be well-formed, and the association is false when G is not balanced+.
// A projection exists for some global types that are not balanced+, so
// a projection alone proves nothing about the processes.
template <typename Ctx, typename G>
    requires global::is_global_well_formed_v<G>
inline constexpr bool association_holds_v =
    detail::proj::association_walk<Ctx, G>::value == detail::proj::AssociationFault::None;

template <typename Ctx, typename G>
consteval void ensure_associated() noexcept {
    global::ensure_global_well_formed<G>();
    if constexpr (global::is_global_well_formed_v<G>) {
        using F = detail::proj::AssociationFault;
        constexpr F fault = detail::proj::association_walk<Ctx, G>::value;
        if constexpr (fault == F::NotBalancedPlus) {
            static_assert(false,
                          "fixy::session::diagnostic [Association_Global_Not_Balanced_Plus]: the global type is not "
                          "balanced+ (Pischke, Masters, Yoshida, Definition 17).  A context can match each projection "
                          "of such a type and still be unsafe.  Call ensure_balanced_plus<G>() to see why.");
        } else if constexpr (fault == F::NotAContext) {
            static_assert(false, "fixy::session::diagnostic [Association_Not_A_Context]: the context is not a "
                                 "TypingContext<RoleState<Role, Queue, Local>...>.");
        } else if constexpr (fault == F::DuplicateRole) {
            static_assert(false,
                          "fixy::session::diagnostic [Association_Duplicate_Role]: a role has two RoleState entries "
                          "in the context.  Give each role exactly one entry.");
        } else if constexpr (fault == F::MissingRole) {
            static_assert(false,
                          "fixy::session::diagnostic [Association_Missing_Role]: a role of the global type has no "
                          "RoleState in the context.  Give each role of G an entry.");
        } else if constexpr (fault == F::ExtraRoleNotTerminated) {
            static_assert(false,
                          "fixy::session::diagnostic [Association_Extra_Role_Not_Terminated]: the context holds a "
                          "role that the global type does not name, and that role has not finished.  Its queue must "
                          "be OutQueue<> and its local type End.");
        } else if constexpr (fault == F::RoleNotProjectable) {
            static_assert(false,
                          "fixy::session::diagnostic [Association_Role_Not_Projectable]: the global type has no "
                          "projection onto a role of the context.  Call ensure_projectable<G, Role>() to see why.");
        } else if constexpr (fault == F::QueueMismatch) {
            static_assert(false,
                          "fixy::session::diagnostic [Association_Queue_Mismatch]: the queue of a role does not "
                          "hold, for some receiver, the messages that the global type has en route from that role.");
        } else if constexpr (fault == F::LocalMismatch) {
            static_assert(false,
                          "fixy::session::diagnostic [Association_Local_Mismatch]: the local type of a role does not "
                          "refine its projection (is_subtype_sync_v).  Branches match by label: a Select can drop "
                          "labels of the projection and an Offer can add labels, in any order.  A Select keeps "
                          "each exit of the projection: it cannot drop the only branch that lets a loop end.  "
                          "subtype_reason_t<Local, Projected> names the failed pair.");
        }
    }
}

// ── The binary view ──────────────────────────────────────────────────
//
// strip_peers_t removes the peer from each message and each Offer.  For
// a global type with two roles each local type has one peer, so the
// stripped types are binary session types, and the projections onto
// the two roles are duals of each other.  This is the bridge to the
// binary handle of fixy/session/Handle.h.
//
// A local type with two peers has no binary view.  Its sends to one
// peer and its receives from the other would share one channel, and the
// label on the wire would reach the wrong process.  So strip_peers_t
// requires a local type that names at most one peer.

// A message of the binary view.  The payload rule labelled below gives
// each Labelled branch its label as the label key, so a choice of the
// binary view is keyed, as the local type that the view strips is.
template <typename Label, typename Payload>
struct Labelled {
    using label = Label;
    using payload = Payload;
};

namespace detail {

// The label key of a message of the binary view is its label without the
// payload.  A binary view has one peer, so the label alone tells its
// branches apart, as the peer and the label do in the local type that the
// view strips.
namespace labelled {
template <typename T>
struct label_of;
template <typename Label, typename Payload>
struct label_of<Labelled<Label, Payload>> {
    using type = Labelled<Label, void>;
};
template <typename T>
using label_of_t = typename label_of<T>::type;
}  // namespace labelled

}  // namespace detail

// The family of the messages of the binary view (fixy/session/Registry.h).
namespace combinators::binary_view {

// The members that stand for the label and the payload.
inline constexpr const char* labelled_members[] = {"label", "payload"};

// A message of the binary view names a label key too, so a choice of the
// binary view is keyed, and the handle sends the label word.
inline constexpr ::fixy::session::transition::payload_rule labelled{
    .shape = ^^Labelled,
    .label_key = ^^detail::labelled::label_of_t,
    .role = ::fixy::session::transition::payload_role::message,
    .value_argument = 1,
    .row_arguments = std::uint64_t{1} << 1,
    .member_names = {labelled_members, 2}};

inline constexpr ::fixy::session::transition::seal payload_rule_seal{
    .kind = ^^::fixy::session::transition::payload_rule, .count = 1};

}  // namespace combinators::binary_view

namespace detail::proj {

// The peers that a local type names, each once.  The primary has no
// definition, so a combinator the walk does not know stops the build.
template <typename T>
struct peer_walk;
template <>
struct peer_walk<End> {
    using type = g::Roles<>;
};
template <>
struct peer_walk<Continue> {
    using type = g::Roles<>;
};
template <typename Q, typename L, typename P, typename K>
struct peer_walk<Send<PeerMsg<Q, L, P>, K>> {
    using type = typename g::detail::role_union<g::Roles<Q>, typename peer_walk<K>::type>::type;
};
template <typename Q, typename L, typename P, typename K>
struct peer_walk<Recv<PeerMsg<Q, L, P>, K>> {
    using type = typename g::detail::role_union<g::Roles<Q>, typename peer_walk<K>::type>::type;
};
template <typename... Bs>
struct peer_walk<Select<Bs...>> {
    using type = typename g::detail::role_union_all<typename peer_walk<Bs>::type...>::type;
};
template <typename Role, typename... Bs>
struct peer_walk<Offer<Sender<Role>, Bs...>> {
    using type = typename g::detail::role_union_all<g::Roles<Role>, typename peer_walk<Bs>::type...>::type;
};
template <typename B>
struct peer_walk<Loop<B>> {
    using type = typename peer_walk<B>::type;
};

}  // namespace detail::proj

template <typename Local>
using local_peers_t = typename detail::proj::peer_walk<Local>::type;

namespace detail::proj {

template <typename T>
struct strip;
template <>
struct strip<End> {
    using type = End;
};
template <>
struct strip<Continue> {
    using type = Continue;
};
template <typename Q, typename L, typename P, typename K>
struct strip<Send<PeerMsg<Q, L, P>, K>> {
    using type = Send<Labelled<L, P>, typename strip<K>::type>;
};
template <typename Q, typename L, typename P, typename K>
struct strip<Recv<PeerMsg<Q, L, P>, K>> {
    using type = Recv<Labelled<L, P>, typename strip<K>::type>;
};
// The crash branch becomes the crash branch of fixy/session/Crash.h, so
// mint_crash_session accepts the binary view of a crash-stop projection.
template <typename Q, typename P, typename K>
struct strip<Recv<PeerMsg<Q, g::CrashLabel, P>, K>> {
    using type = Recv<Crash<Q>, typename strip<K>::type>;
};
template <typename... Bs>
struct strip<Select<Bs...>> {
    using type = Select<typename strip<Bs>::type...>;
};
template <typename Role, typename... Bs>
struct strip<Offer<Sender<Role>, Bs...>> {
    using type = Offer<typename strip<Bs>::type...>;
};
template <typename B>
struct strip<Loop<B>> {
    using type = Loop<typename strip<B>::type>;
};

}  // namespace detail::proj

template <typename Local>
    requires(local_peers_t<Local>::size <= 1)
using strip_peers_t = typename detail::proj::strip<Local>::type;

// ── The view of a pair of roles ──────────────────────────────────────
//
// pair_view_t<Local, Peer> is the binary protocol between the role of the
// local type Local and the role Peer.  It keeps each message to or from
// Peer, drops each message of another peer, and then strips the peers.  So
// the views of the two roles of a pair are duals of each other, and the
// two ends of one carrier between them run dual protocols.  This is the
// protocol of a carrier that joins two roles of a global type with three
// or more roles.
//
// A choice toward another peer goes when each of its branches gives one
// view toward Peer, since Peer cannot see which branch the role took.  A
// choice whose branches give two views has no pair view, and the alias
// does not compile.  A loop with no message toward Peer is End.  A
// Versioned root stays at the root of the view with its versions.

namespace detail::proj {

// The peer of a choice: the peer of the message of its first branch.
template <typename Branch>
struct choice_peer;
template <typename Q, typename L, typename P, typename K>
struct choice_peer<Send<PeerMsg<Q, L, P>, K>> {
    using type = Q;
};

// The one view of the branches of a choice toward another peer.  Two
// branches with two views have no definition.
template <typename... Views>
struct one_view;
template <typename View, typename... Others>
    requires(std::is_same_v<View, Others> && ...)
struct one_view<View, Others...> {
    using type = View;
};

template <typename T, typename Peer>
struct toward;
template <typename Peer>
struct toward<End, Peer> {
    using type = End;
};
template <typename Peer>
struct toward<Continue, Peer> {
    using type = Continue;
};
template <typename Q, typename L, typename P, typename K, typename Peer>
struct toward<Send<PeerMsg<Q, L, P>, K>, Peer> {
    using type = std::conditional_t<std::is_same_v<Q, Peer>, Send<PeerMsg<Q, L, P>, typename toward<K, Peer>::type>,
                                    typename toward<K, Peer>::type>;
};
template <typename Q, typename L, typename P, typename K, typename Peer>
struct toward<Recv<PeerMsg<Q, L, P>, K>, Peer> {
    using type = std::conditional_t<std::is_same_v<Q, Peer>, Recv<PeerMsg<Q, L, P>, typename toward<K, Peer>::type>,
                                    typename toward<K, Peer>::type>;
};
template <typename B, typename... Bs, typename Peer>
    requires std::is_same_v<typename choice_peer<B>::type, Peer>
struct toward<Select<B, Bs...>, Peer> {
    using type = Select<typename toward<B, Peer>::type, typename toward<Bs, Peer>::type...>;
};
template <typename B, typename... Bs, typename Peer>
    requires(!std::is_same_v<typename choice_peer<B>::type, Peer>)
struct toward<Select<B, Bs...>, Peer> {
    using type = typename one_view<typename toward<B, Peer>::type, typename toward<Bs, Peer>::type...>::type;
};
template <typename Role, typename... Bs, typename Peer>
    requires std::is_same_v<Role, Peer>
struct toward<Offer<Sender<Role>, Bs...>, Peer> {
    using type = Offer<Sender<Role>, typename toward<Bs, Peer>::type...>;
};
template <typename Role, typename... Bs, typename Peer>
    requires(!std::is_same_v<Role, Peer>)
struct toward<Offer<Sender<Role>, Bs...>, Peer> {
    using type = typename one_view<typename toward<Bs, Peer>::type...>::type;
};
template <typename B, typename Peer>
struct toward<Loop<B>, Peer> {
    using body = typename toward<B, Peer>::type;
    using type = std::conditional_t<local_peers_t<body>::size == 0, End, Loop<body>>;
};

template <typename Local, typename Peer>
struct pair_view {
    using type = typename strip<typename toward<Local, Peer>::type>::type;
};
template <::fixy::session::Versions V, typename Local, typename Peer>
struct pair_view<Versioned<V, Local>, Peer> {
    using type = Versioned<V, typename pair_view<Local, Peer>::type>;
};

}  // namespace detail::proj

template <typename Local, typename Peer>
using pair_view_t = typename detail::proj::pair_view<Local, Peer>::type;

// ── Liveness under crash-stop failures ───────────────────────────────
//
// Theorem 4.31 of the crash-stop paper: a typing context associated
// (Definition 4.19) with a global type G that has no runtime constructs,
// for a set R of reliable roles, is R-safe, R-deadlock-free and R-live.
// R-liveness (Definition 4.28) quantifies over fair paths, and a fair
// path has three clauses (Definition 4.27): each enabled send eventually fires
// (F1), each enabled receive eventually fires (F2), and each enabled
// crash detection eventually fires (F3).  Without F3 a path can ignore
// a crash for ever and still count as fair.  Definition 17 of the
// CONCUR 2022 paper of Barwell, Scalas, Yoshida and Zhou lacks F3.  The
// technical report arXiv 2207.02015, version 3 of 2023-02-22, has it as
// clause (2).  A runtime monitor of this liveness checks F3 beside F1
// and F2: a receiver whose peer has crashed, with an empty queue from
// that peer, must eventually take its crash branch.  CrashWatched::branch
// of fixy/session/CrashTransport.h takes it on the first poll that finds
// the queue empty and the peer crashed.
//
// The predicate asks for three conditions, each at least as strong as
// the hypothesis of the theorem:
//
//   - G is well-formed and has no runtime construct: no EnRoute node and
//     no crash annotation.
//   - G is balanced+ (fixy/session/Global.h).  The crash-stop theorem
//     does not ask for it.  With it the verdict also holds in the
//     asynchronous theory of fixy/session/Liveness.h.
//   - G projects under R onto each of its roles (project_crash_t).
//
// The context made of these projections, with empty queues, is then
// R-live.  crash_projected_context_t of fixy/session/CrashAssociation.h
// builds that context.  crash_association_holds_v in the same header is
// association under crashes (Definition 4.19): it relates a
// configuration with crashed roles and queued messages to a state
// ⟨C; G⟩.  The predicate here reads only a G that has no runtime
// construct, so it reads no configuration.  The result covers one
// session, as in fixy/session/Liveness.h.

template <typename G, typename Reliable>
struct CrashLiveness {};

namespace detail::proj {

template <typename G, typename Reliable, typename RL>
struct each_role_crash_projects;
template <typename G, typename Reliable, typename... Rs>
struct each_role_crash_projects<G, Reliable, g::Roles<Rs...>>
    : std::bool_constant<(!is_projection_failure_v<typename decltype(project_under<G, Rs, Reliable>())::type> && ...)> {
};

template <typename G, typename Reliable, typename RL>
struct first_crash_unprojectable {
    using type = void;
};
template <typename G, typename Reliable, typename R, typename... Rest>
struct first_crash_unprojectable<G, Reliable, g::Roles<R, Rest...>> {
    using type = std::conditional_t<is_projection_failure_v<typename decltype(project_under<G, R, Reliable>())::type>,
                                    R, typename first_crash_unprojectable<G, Reliable, g::Roles<Rest...>>::type>;
};

template <typename G>
inline constexpr bool holds_runtime_construct_v = g::holds_en_route_v<G> || g::crashed_roles_t<G>::size != 0;

}  // namespace detail::proj

template <typename Q>
struct is_crash_live_by_construction : std::false_type {};
template <typename G, typename... Rs>
struct is_crash_live_by_construction<CrashLiveness<G, ReliableSet<Rs...>>> : std::bool_constant<[] {
    if constexpr (global::is_balanced_plus_v<G>) {
        if constexpr (detail::proj::holds_runtime_construct_v<G>) {
            return false;
        } else {
            return detail::proj::each_role_crash_projects<G, ReliableSet<Rs...>, global::roles_t<G>>::value;
        }
    } else {
        return false;
    }
}()> {};

template <typename G, typename Reliable>
inline constexpr bool crash_live_by_construction_v = is_crash_live_by_construction<CrashLiveness<G, Reliable>>::value;

template <typename G, typename Reliable>
consteval void ensure_crash_live_by_construction() noexcept {
    global::ensure_balanced_plus<G>();
    if constexpr (global::is_balanced_plus_v<G>) {
        if constexpr (detail::proj::holds_runtime_construct_v<G>) {
            static_assert(false,
                          "fixy::session::diagnostic [Crash_Liveness_Runtime_Construct]: the global type holds an "
                          "EnRoute node or a crash annotation.  Theorem 4.31 of the crash-stop paper covers a global "
                          "type written at design time.  Check the protocol, not a state it reaches.");
        } else if constexpr (is_reliable_set<Reliable>::value) {
            using role = typename detail::proj::first_crash_unprojectable<G, Reliable, global::roles_t<G>>::type;
            if constexpr (!std::is_void_v<role>) {
                ensure_crash_projectable<G, role, Reliable>();
            }
        } else {
            ensure_crash_projectable<G, void, Reliable>();
        }
    }
}

namespace detail::proj::witness {

using global::detail::witness::RoleA;
using global::detail::witness::RoleB;
using global::detail::witness::LabelX;

// RoleB detects the crash of RoleA.
using DetectsCrash = global::detail::witness::WithCrashBranch;
// RoleB would wait for ever for a RoleA that crashed.
using NoCrashBranch = global::detail::witness::Once;

}  // namespace detail::proj::witness

}  // namespace fixy::session

template <>
struct foundation::contracts::armed_cell<::fixy::session::is_projection_failure> {
    using accepts = witnesses<::fixy::session::NotProjectable<::fixy::session::projection_failure::MergeShapeMismatch>,
                              ::fixy::session::NotProjectable<int>>;
    using refuses = witnesses<int, ::fixy::session::Projected<::fixy::session::OutQueue<>, ::fixy::session::End>,
                              ::fixy::session::End>;
};

template <>
struct foundation::contracts::armed_cell<::fixy::session::is_crash_live_by_construction> {
    using accepts = witnesses<
        ::fixy::session::CrashLiveness<::fixy::session::global::End, ::fixy::session::NoReliableRoles>,
        ::fixy::session::CrashLiveness<::fixy::session::detail::proj::witness::DetectsCrash,
                                       ::fixy::session::NoReliableRoles>,
        ::fixy::session::CrashLiveness<::fixy::session::detail::proj::witness::NoCrashBranch,
                                       ::fixy::session::ReliableSet<::fixy::session::detail::proj::witness::RoleA>>>;
    using refuses = witnesses<
        int,
        ::fixy::session::CrashLiveness<::fixy::session::detail::proj::witness::NoCrashBranch,
                                       ::fixy::session::NoReliableRoles>,
        ::fixy::session::CrashLiveness<::fixy::session::detail::proj::witness::DetectsCrash,
                                       ::fixy::session::ReliableSet<::fixy::session::detail::proj::witness::RoleA>>,
        ::fixy::session::CrashLiveness<::fixy::session::global::detail::witness::SenderCrashed,
                                       ::fixy::session::NoReliableRoles>,
        ::fixy::session::CrashLiveness<::fixy::session::global::detail::witness::Starves,
                                       ::fixy::session::NoReliableRoles>>;
};
