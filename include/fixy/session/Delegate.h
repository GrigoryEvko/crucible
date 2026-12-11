#pragma once

// Delegation: a message that carries a live endpoint of a different
// session.
//
// A sender hands an endpoint of a session to a peer as the payload of a
// message.  This is the throw and catch of higher-order session types
// (Honda, Vasconcelos and Kubo, ESOP 1998).  mint_delegated_session moves
// the live handle of the endpoint into a DelegatedSession.  The handle
// keeps the tokens of its permission set in its slots, so the tokens move
// with it.  The sender then holds a moved-from handle and no token of the
// endpoint.  The session stays live, and its record in
// fixy/session/Watch.h moves with the handle.  The recipient calls accept()
// and gets the handle at the same protocol position, with its tokens.
//
// The rules:
//
//   1. Only mint_delegated_session builds a DelegatedSession.  Its
//      constructor takes a DelegationKey, which only the delegation door
//      makes, and the type is not trivially copyable and not an
//      implicit-lifetime type.  So no code builds one from bytes or from a
//      Resource that no handle owned.
//   2. A DelegatedSession is linear.  It moves and never copies.  A
//      DelegatedSession that is destroyed or assigned over before
//      accept() drops the handle it holds, so the abandonment policy of
//      the handle acts: it aborts, it sends the cancellation, or under
//      check::Off it does nothing.
//   3. A delegated position states the whole rest of its protocol.  A
//      handle outside every Loop delegates as it is.  A handle inside a
//      Loop or a Rec delegates at its closed position: each Continue of its
//      loop becomes the loop, so the recipient runs a handle with no loop
//      context.  A handle whose loop context holds an entry set cannot
//      delegate, because its iteration must give the set back.  A handle
//      that a callback entry or a forked channel owns carries the brand of
//      its body in that context, and the body must return it, so it cannot
//      delegate either.
//   4. A hand-off changes no permission set of the session that carries it.
//      The endpoint keeps the tokens of its own set in its slots, and those
//      slots are the one ledger of the tokens, so the recipient holds the
//      tokens that the handle claims, and the sender holds none of them.
//      The slot tags of each handle are in its type.  So a send and a
//      receive of the hand-off check at compile time that the tags of the
//      endpoint name no region of the set of the sender or of the recipient
//      (SendablePayload and ReceivablePayload of fixy/session/Flow.h).  One
//      region in the set of a handle and in the set of an endpoint that it
//      holds is two claims on that region.
//   5. The payload order is contravariant in the protocol of the endpoint
//      (the axiom delegation_contravariant of fixy/session/Subtype.h).
//   6. A protocol that sends an endpoint of a session to a peer of that
//      session is refused at every mint (DelegatesToNoOwnPeer in
//      fixy/session/Flow.h).
//
// Crash sessions and checkpoint sessions refuse a payload that delegates
// (payload_conveys_delegation_v), because their theories have no
// delegation.
//
// ── The delegation heads ─────────────────────────────────────────────
//
// This header defines Delegate<T, K> and Accept<T, K>, two heads that
// state a hand-off in the protocol type, and registers them in its own
// family of the registry.  The payload walk of fixy/session/Admission.h
// reads the registry where the row of a protocol is first asked, so it
// classifies each head that this header registers.
//
// No mint admits a protocol that holds one of the two heads.  The
// permission-flow walk of fixy/session/Admission.h refuses a head that it
// does not know, and no handle has a step for them.  A hand-off that
// runs is a Send of a DelegatedSession.  The queries below read the
// hand-off that a protocol type states.

#include <fixy/session/Flow.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Subtype.h>
#include <foundation/NoObject.h>
#include <foundation/contracts/Armed.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <meta>
#include <new>
#include <type_traits>
#include <utility>

namespace fixy::session {

// The delegation heads.  Delegate<T, K> sends an endpoint of protocol T
// and then continues as K.  Accept<T, K> receives an endpoint of
// protocol T and then continues as K.  The endpoint itself travels, not
// the view of its peer, so the dual of each head keeps T as it is.
template <typename T, typename K>
struct Delegate {
    using delegated_proto = T;
    using next = K;
};

template <typename T, typename K>
struct Accept {
    using delegated_proto = T;
    using next = K;
};

namespace detail {

// A DelegatedSession that already gave its endpoint away holds none.  An
// accept() on it would build a second handle over a Resource that moved.
[[noreturn, gnu::cold, gnu::noinline]] inline void report_delegation_taken() noexcept {
    std::fputs("fixy::session: ACCEPT OF AN EMPTY DELEGATION\n"
               "The DelegatedSession was moved from or accepted, and it holds no endpoint.  Accept the value\n"
               "that the move or the receive returned.\n",
               stderr);
    std::abort();
}

// The flag that tells that a DelegatedSession holds its endpoint, for a
// handle whose policy keeps no state (check::Off).  Under a checking policy
// the handle keeps its own consumed flag and the payload reads that one, so
// this form takes no byte and a move stores nothing in it.
template <bool IsKept>
struct presence_flag {
    bool holds_endpoint = true;
};

template <>
struct presence_flag<false> {};

}  // namespace detail

class DelegationDoor;

// The key of the DelegatedSession constructor.  Only the delegation door
// makes one, and the door states the gate of the mint first.  The key has
// the shape that the section on passkeys of fixy/session/Handle.h names.
class DelegationKey final {
    constexpr DelegationKey() noexcept {}
    friend class DelegationDoor;

public:
    DelegationKey(const DelegationKey&) = delete("a delegation key exists only for the one call that its maker "
                                                 "passes it to");
    DelegationKey& operator=(const DelegationKey&) = delete("a delegation key is never stored");
    constexpr ~DelegationKey() noexcept {}
};

template <typename InnerProto, typename Resource, typename Policy, typename InnerPS>
class [[nodiscard]] DelegatedSession {
    using handle_type = SessionHandle<InnerProto, Resource, void, Policy, InnerPS>;
    static constexpr bool is_nothrow_move = std::is_nothrow_move_constructible_v<handle_type>;

    // Under a checking policy a move and an accept mark the handle consumed,
    // so the liveness of the handle tells that the payload holds the
    // endpoint.  Under check::Off the handle keeps no state, and the payload
    // keeps a flag of its own.
    static constexpr bool keeps_own_flag = !Policy::checks_abandonment;

    // The endpoint, with the tokens of its set in its slots.
    handle_type handle_;
    [[no_unique_address]] detail::presence_flag<keeps_own_flag> presence_{};

    // The payload gave its endpoint away: a move or an accept took it.
    constexpr void clear_presence_() noexcept {
        if constexpr (keeps_own_flag) presence_.holds_endpoint = false;
    }

public:
    using inner_proto = InnerProto;
    using inner_perm_set = InnerPS;
    using resource_type = Resource;
    using abandonment_policy = Policy;

    // The constructor takes the delegation key, which only the delegation
    // door makes.  The door gives a live handle.
    constexpr DelegatedSession(DelegationKey const&, handle_type&& handle) noexcept(is_nothrow_move)
        : handle_{std::move(handle)} {}

    constexpr DelegatedSession(DelegatedSession&& other) noexcept(is_nothrow_move)
        : handle_{std::move(other.handle_)}, presence_{other.presence_} {
        other.clear_presence_();
    }

    // An assignment over a DelegatedSession that still holds an endpoint
    // drops that endpoint first, as an assignment over a live handle does.
    // The handle ends and the assignment builds it again in place, because
    // a handle whose set holds a loan state has no assignment.  A move that
    // can throw is refused.  A throw between the end and the build would end
    // the handle two times.
    //
    // The kind self-move of the rule must-consume refuses each self-move
    // that one function names.  The guard stays as the run-time backstop of
    // an alias through two names, such as two reference parameters, where
    // the end of the handle would destroy the source of its own build.
    constexpr DelegatedSession& operator=(DelegatedSession&& other) noexcept
        requires is_nothrow_move
    {
        if (this == &other) [[unlikely]]
            return *this;
        handle_.~handle_type();
        ::new(static_cast<void*>(&handle_)) handle_type{std::move(other.handle_)};
        presence_ = other.presence_;
        other.clear_presence_();
        return *this;
    }

    DelegatedSession(const DelegatedSession&) =
        delete("a DelegatedSession holds one endpoint.  A copy is a second holder of the endpoint");
    DelegatedSession& operator=(const DelegatedSession&) =
        delete("a DelegatedSession holds one endpoint.  A copy is a second holder of the endpoint");

    // A DelegatedSession that no recipient accepted drops the handle it
    // holds, so the abandonment policy of the handle acts.
    ~DelegatedSession() = default;

    [[nodiscard]] constexpr bool holds_endpoint() const noexcept {
        if constexpr (keeps_own_flag) {
            return presence_.holds_endpoint;
        } else {
            return handle_.is_live();
        }
    }

    // Gives the recipient the handle at the delegated position, with the
    // tokens of its set in its slots.  An accept on a DelegatedSession that
    // holds no endpoint aborts.  The check stays in each build, as the
    // liveness check of a handle does, for a payload behind a pointer, in an
    // Option, a member or a capture, which the rule must-consume does not read.
    [[nodiscard]] constexpr handle_type accept() && noexcept(is_nothrow_move) {
        if (!holds_endpoint()) [[unlikely]]
            detail::report_delegation_taken();
        clear_presence_();
        return handle_type{std::move(handle_)};
    }
};

// The family of the delegation heads and of the hand-off
// (fixy/session/Registry.h).  A delegation head is a step, and the protocol
// of the endpoint is its payload.  The payload is invariant, so this layer
// states no refinement between two delegated protocols at a head.  The
// payload order orders the DelegatedSession that a Send carries, by the
// axiom below.  The delegated protocol becomes a session of its own, so it
// is well-formed outside every Loop, and an empty choice in it is found.
//
// The payload walk of fixy/session/Classification.h reads the permission
// set of the endpoint of a hand-off at argument 3, and the row of a
// hand-off is the row of the protocol of its endpoint, argument 0.
namespace combinators::delegation {

inline constexpr ::fixy::session::transition::combinator delegate{.shape = ^^Delegate,
                                                                  .kind = ::fixy::session::transition::shape_kind::step,
                                                                  .direction =
                                                                      ::fixy::session::transition::polarity::output,
                                                                  .dual = ^^Accept,
                                                                  .payload_is_protocol = true};

inline constexpr ::fixy::session::transition::combinator accept{.shape = ^^Accept,
                                                                .kind = ::fixy::session::transition::shape_kind::step,
                                                                .direction =
                                                                    ::fixy::session::transition::polarity::input,
                                                                .dual = ^^Delegate,
                                                                .payload_is_protocol = true};

inline constexpr ::fixy::session::transition::seal combinator_seal{.kind = ^^::fixy::session::transition::combinator,
                                                                   .count = 2};

inline constexpr ::fixy::session::transition::payload_rule delegated_session{
    .shape = ^^DelegatedSession,
    .role = ::fixy::session::transition::payload_role::hand_off,
    .value_argument = 0,
    .set_argument = 3,
    .row_arguments = std::uint64_t{1}};

inline constexpr ::fixy::session::transition::seal payload_rule_seal{
    .kind = ^^::fixy::session::transition::payload_rule, .count = 1};

}  // namespace combinators::delegation

namespace detail::delegation {

// A delegated endpoint weakens to another one when the Resource, the policy
// and the set are the same and the protocol of the other refines its
// protocol.
[[nodiscard]] consteval bool delegation_weakens(std::meta::info sub, std::meta::info super) {
    namespace order = ::fixy::session::detail::payload_order;
    if (!order::is_unqualified_of(sub, ^^DelegatedSession) || !order::is_unqualified_of(super, ^^DelegatedSession)) {
        return false;
    }
    for (std::size_t index = 1; index < 4; ++index) {
        if (order::argument_at(sub, index) != order::argument_at(super, index)) return false;
    }
    return ::fixy::session::detail::subtype::sync_verdict(order::argument_at(super, 0), order::argument_at(sub, 0))
        .holds;
}

template <typename T, typename U>
concept DelegationWeakens = delegation_weakens(^^T, ^^U);

}  // namespace detail::delegation

// A delegated endpoint is below another when its protocol is refined by
// the protocol of the other, and the Resource, the policy and the set are
// the same.
namespace payload_axioms::delegation {

inline constexpr ::fixy::session::transition::subsort_axiom delegation_contravariant{
    .weakens = ^^detail::delegation::DelegationWeakens};

inline constexpr ::fixy::session::transition::seal axiom_seal{.kind = ^^::fixy::session::transition::subsort_axiom,
                                                              .count = 1};

}  // namespace payload_axioms::delegation

namespace detail {

// True when the type is a handle that can delegate: a handle outside every
// Loop, or a handle whose loop context is a Loop or a Rec alone, with no
// entry set and no brand.  The door closes the loop context of such a handle
// first (HandleFactory::close_loop_context), so the delegated position states
// the whole rest of its protocol.  The test is a function at namespace scope
// that is not a template, so no translation unit can specialize it to
// delegate a handle with an entry set or a brand.
[[nodiscard]] consteval bool is_delegatable_handle(std::meta::info handle) {
    if (!std::meta::has_template_arguments(handle) || std::meta::template_of(handle) != (^^SessionHandle)) return false;
    const std::meta::info loop_ctx = std::meta::dealias(std::meta::template_arguments_of(handle)[2]);
    return loop_ctx == (^^void) || is_closable_loop_ctx(loop_ctx);
}

}  // namespace detail

// True when H is a session handle that can travel as a DelegatedSession.
template <typename H>
concept DelegatableHandle = detail::is_delegatable_handle(^^H);

// The door that builds a DelegatedSession, and the one friend of
// DelegationKey.  Each public member states the whole gate of
// mint_delegated_session, so a direct call is no weaker than the mint.  The
// class is final, and no object of it exists.
class DelegationDoor final : ::foundation::NoObject<DelegationDoor> {
public:
    // Moves the live handle, with the tokens in its slots, into the payload.
    // A consumed handle aborts here, as at every operation, and the report
    // names the site of its mint.
    template <typename Proto, typename Resource, AbandonmentPolicy Policy, typename PS>
        requires DelegatableHandle<SessionHandle<Proto, Resource, void, Policy, PS>>
    [[nodiscard]] static constexpr DelegatedSession<Proto, Resource, Policy, PS>
    give(SessionHandle<Proto, Resource, void, Policy, PS>&& handle) noexcept(
        std::is_nothrow_move_constructible_v<Resource>) {
        HandleFactory::require_live(handle);
        return DelegatedSession<Proto, Resource, Policy, PS>{DelegationKey{}, std::move(handle)};
    }

    // A handle inside a Loop or a Rec travels at its closed position: each
    // Continue of its loop becomes the loop, and the recipient gets a handle
    // with no loop context.  The sender gives the handle away in its turn, so
    // a use of it after the give is a use after a move.
    template <typename Proto, typename Resource, typename LoopCtx, AbandonmentPolicy Policy, typename PS>
        requires(!std::is_void_v<LoopCtx>) && DelegatableHandle<SessionHandle<Proto, Resource, LoopCtx, Policy, PS>>
    [[nodiscard]] static constexpr auto give(SessionHandle<Proto, Resource, LoopCtx, Policy, PS>&& handle) noexcept(
        std::is_nothrow_move_constructible_v<Resource>) {
        HandleFactory::require_live(handle);
        using Closed = detail::closed_position_t<Proto, LoopCtx>;
        return DelegatedSession<Closed, Resource, Policy, PS>{DelegationKey{},
                                                              HandleFactory::close_loop_context(std::move(handle))};
    }
};

// Moves the live handle into the payload that carries it.  The handle keeps
// the tokens of its permission set in its slots, so the sender keeps no
// token of the endpoint, and the recipient gets them with the handle.  The
// payload travels as the value of a Send.
template <typename H>
    requires DelegatableHandle<H>
[[nodiscard]] constexpr auto
mint_delegated_session(H handle) noexcept(std::is_nothrow_move_constructible_v<typename H::resource_type>) {
    return DelegationDoor::give(std::move(handle));
}

// ── Queries over the delegation heads ────────────────────────────────

// True when the head of P, under its VendorPinned wrappers, is a
// Delegate or an Accept.  Each trait is an alias and each _v form is a
// concept, so no program can specialize one to change its answer.
template <typename P>
using is_delegate = std::bool_constant<detail::head_is(^^P, ^^Delegate)>;

template <typename P>
using is_accept = std::bool_constant<detail::head_is(^^P, ^^Accept)>;

template <typename P>
concept is_delegate_v = detail::head_is(^^P, ^^Delegate);

template <typename P>
concept is_accept_v = detail::head_is(^^P, ^^Accept);

// True when CarrierProto is a Delegate that hands off an endpoint of
// DelegatedProto.
template <typename CarrierProto, typename DelegatedProto>
concept DelegatesTo =
    is_delegate_v<CarrierProto> && std::is_same_v<typename CarrierProto::delegated_proto, DelegatedProto>;

// True when CarrierProto is an Accept that receives an endpoint of
// DelegatedProto.
template <typename CarrierProto, typename DelegatedProto>
concept AcceptsFrom =
    is_accept_v<CarrierProto> && std::is_same_v<typename CarrierProto::delegated_proto, DelegatedProto>;

}  // namespace fixy::session

// ── Armed cell ───────────────────────────────────────────────────────

namespace fixy::session::detail::delegation_head_armed_witness {
using Carried = Send<int, End>;
using Hands = Delegate<Carried, End>;
using Takes = Accept<Carried, End>;
using PinnedHands = VendorPinned<VendorBackend::NV, Hands>;
}  // namespace fixy::session::detail::delegation_head_armed_witness

// A Delegate under a VendorPinned is still a Delegate.  A Send of a
// protocol is no hand-off.
template <>
struct foundation::contracts::armed_cell<::fixy::session::is_delegate> {
    using accepts = witnesses<::fixy::session::detail::delegation_head_armed_witness::Hands,
                              ::fixy::session::detail::delegation_head_armed_witness::PinnedHands>;
    using refuses = witnesses<
        int, ::fixy::session::detail::delegation_head_armed_witness::Takes,
        ::fixy::session::Send<::fixy::session::detail::delegation_head_armed_witness::Carried, ::fixy::session::End>>;
};

template <>
struct foundation::contracts::armed_cell<::fixy::session::is_accept> {
    using accepts = witnesses<::fixy::session::detail::delegation_head_armed_witness::Takes>;
    using refuses = witnesses<
        int, ::fixy::session::detail::delegation_head_armed_witness::Hands,
        ::fixy::session::Recv<::fixy::session::detail::delegation_head_armed_witness::Carried, ::fixy::session::End>>;
};

// The two traits are aliases, and the roster walk of
// foundation/contracts/ArmedRoster.h finds class templates only.  Two
// assertions in the check file of this header read the two cells.
