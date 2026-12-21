#pragma once

// The session-type protocol DSL.  A protocol is a type built from Send,
// Recv, Select, Offer, Loop, Continue, Rec, Var, End, VendorPinned,
// Retired and Named, and
// from the combinators that an extension header registers.  The two
// endpoints of one channel agree when their protocols are duals.  The
// extensions register their own combinators: Delegate and Accept in
// fixy/session/Delegate.h, Stop in fixy/session/Crash.h, and Commit, Roll
// and Abort in fixy/session/Checkpoint.h.  No plain protocol holds Stop or
// a checkpoint primitive.
//
// Select is an internal choice: this endpoint picks the branch and tells
// the peer which one.  Offer is an external choice: the peer picks, and
// this endpoint dispatches on the label it receives.  Duality swaps the
// two, so the Select of one side always faces the Offer of the other
// side, and a Send always faces a Recv.
//
// Recursion is iso-recursive.  A handle is never positioned at a Loop.
// The factory unrolls one iteration and positions the handle at the
// loop body, with the Loop itself as the LoopCtx.  Continue resolves
// against that context, so it binds the nearest Loop above it, and a
// nested Loop shadows the outer one for the length of its body.
//
// ── One algebra, one registry ─────────────────────────────────────────
//
// The combinators are registered in `fixy::session::combinators`, and
// every operation here is one algebra of the transition fold in
// fixy/session/Fold.h: duality, composition, composition at
// one branch, well-formedness, terminality and the empty-choice test.
// The registration contract is stated in fixy/session/Registry.h.
//
// Each query reads the registry and fails closed.  A type that is not a
// registered combinator stops the build with a message that names it.
// The registry is sealed: every combinator of the layer is registered
// in this header, and a registration anywhere else stops the build.
//
// No trait here is a template that a user can specialize.  A class
// spelling such as dual_of or is_well_formed is an alias template, and a
// boolean spelling such as is_well_formed_v is a concept, so each
// specialization of one is a compile error.  The fold recurses in place,
// so no template of this layer answers for a child node either.
//
// This header holds the type level only.  Nothing here has a runtime
// representation, so nothing here depends on the abandonment policy.
// The handle and that policy are in fixy/session/Handle.h.
//
// No loop context carries an epoch.  The lattices of an epoch are in
// foundation: foundation/algebra/lattices/StrongCounterLattice.h holds
// EpochLattice and GenerationLattice.  A loop context has four forms, and
// one function reads them (the section on the loop context).

#include <fixy/session/Fold.h>
#include <fixy/session/Registry.h>
#include <fixy/session/Wire.h>
#include <foundation/algebra/lattices/VendorLattice.h>
#include <foundation/reflect/Anchor.h>
#include <foundation/reflect/Refusal.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>
#include <type_traits>
#include <utility>

namespace fixy::session {

using ::foundation::algebra::lattices::VendorBackend;

// ── Combinators ──────────────────────────────────────────────────────

template <typename T, typename Rest>
struct Send {
    using message_type = T;
    using next = Rest;
};

template <typename T, typename Rest>
struct Recv {
    using message_type = T;
    using next = Rest;
};

// Internal choice: this endpoint picks one of Branches...
template <typename... Branches>
struct Select {
    static constexpr std::size_t branch_count = sizeof...(Branches);
    using branches_tuple = std::tuple<Branches...>;
};

// Names the role that signals a choice, as the first template argument
// of an Offer or a Select:
//
//   Offer<Sender<Alice>, Recv<Msg, End>, Recv<Crash<Alice>, Recovery>>
//
// A two-party Offer needs no note, because "the peer" is clear.  A
// multiparty local protocol can hold Offers that different roles
// signal, and crash analysis must know which role signals an Offer.
// On a Select the note names the local role, which picks the branch.
// Duality keeps the note, so the two endpoints name the same role.  The
// note is not a branch.
template <typename Role>
struct Sender {
    using role_type = Role;
};

// The sender of an Offer with no note.  It is not a role a user writes.
// It tells a note from its absence at the type level, and it matches
// every peer in crash analysis.
struct AnonymousPeer {};

// External choice: the peer picks one of Branches...
template <typename... Branches>
struct Offer {
    static constexpr std::size_t branch_count = sizeof...(Branches);
    using branches_tuple = std::tuple<Branches...>;
    using sender = AnonymousPeer;
};

// `branch_count` and `branches_tuple` count the real branches only.
template <typename Role, typename... Branches>
struct Offer<Sender<Role>, Branches...> {
    static constexpr std::size_t branch_count = sizeof...(Branches);
    using branches_tuple = std::tuple<Branches...>;
    using sender = Role;
};

// A Select with a note.  `branch_count` and `branches_tuple` count the
// real branches only.
template <typename Role, typename... Branches>
struct Select<Sender<Role>, Branches...> {
    static constexpr std::size_t branch_count = sizeof...(Branches);
    using branches_tuple = std::tuple<Branches...>;
};

template <typename OfferType>
using offer_sender = std::type_identity<typename OfferType::sender>;

template <typename OfferType>
using offer_sender_t = typename OfferType::sender;

template <typename Body>
struct Loop {
    using body = Body;
};

struct Continue {};

// A named recursion binder and its back node.  Var<Name> binds the nearest
// Rec<Name, Body> above it, so a body inside a nested loop can continue an
// outer loop by its name:
//
//   struct Outer {};
//   struct Inner {};
//   using Two = Rec<Outer, Recv<int, Rec<Inner, Select<Send<int, Var<Inner>>, Send<bool, Var<Outer>>>>>>;
//
// A Continue binds the nearest binder, a Loop or a Rec.  The name is a
// class, and a Rec does not stand inside a Rec of the same name: an inner
// binder of the same name would hide the outer one, which Var exists to
// reach.  Two protocols that differ only in the names of their binders are
// one protocol: each comparison and each digest reads a Var by the
// position of its binder (the section on recursion of
// fixy/session/Fold.h).
template <typename Name, typename Body>
struct Rec {
    using name = Name;
    using body = Body;
};

template <typename Name>
struct Var {
    using name = Name;
};

struct End {};

// Declares the vendor that an upper-layer session runs against.  The
// structural operations see through it.  Refinement compares its value
// for equality, and well-formedness refuses VendorBackend::None, which
// names no kernel.
template <VendorBackend V, typename Proto>
struct VendorPinned : Proto {
    using protocol = Proto;
    static constexpr VendorBackend vendor_backend = V;
};

// Retires the wire number Number of the keyed choice or keyed step Proto:
//
//   using Menu = Retired<4, Select<Send<Labelled<Grow, void>, End>, Send<Labelled<Shrink, void>, End>>>;
//
// No label of Proto declares Number, because a peer of an older version
// still reads the number as the label that it named.  Proto declares the
// number of each of its labels.  Rule 9 of the section on branches and
// labels of fixy/session/Fold.h states the rule, and a chain of Retired
// retires each number one time.  The structural operations see through the
// wrapper, and refinement compares its number for equality.
template <std::uint64_t Number, typename Proto>
struct Retired : Proto {
    using protocol = Proto;
    static constexpr std::uint64_t retired_number = Number;
};

// Declares the versions that the protocol Proto speaks, at the root of a
// protocol:
//
//   using Resize = Versioned<Versions{.oldest = 2, .current = 3}, Select<...>>;
//
// Each label of Proto declares a wire number, and label_since and
// label_until of fixy/session/LabelWord.h give the versions that have it.
// at_version_t<P, V> below is the protocol of version V, and a handle of P
// itself steps the current version.  The section on versions of
// fixy/session/Fold.h states the rules.
template <::fixy::session::Versions V, typename Proto>
struct Versioned : Proto {
    using protocol = Proto;
    static constexpr ::fixy::session::Versions versions = V;
};

// The payload of the Otherwise arm of an Offer.  No endpoint sends it, and
// it is no label, so the arm has no word on the wire.
struct UnknownWord {};

// The arm of an Offer that a word enters when no branch of the Offer names
// it:
//
//   using Reader = Offer<Recv<Labelled<Grow, int>, End>, Otherwise<End>>;
//
// The arm is a branch that is no label, so the rules on such branches of
// fixy/session/Fold.h hold for it: it stands last, at most one time, and
// only in an Offer.  branch() calls its handler with an OtherwiseEntry of
// fixy/session/Handle.h, which holds the word and the handle at K.  The arm
// is a policy of the reader for a sender of a later version, such as a log
// that a later build replays.  So the digest of a versioned protocol reads
// no Otherwise arm (fixy/session/VersionedSession.h).
template <typename K>
using Otherwise = Recv<UnknownWord, K>;

// A named state.  Name is a class with a member type `protocol`, and the
// state stands for that protocol at each place where it stands:
//
//   struct Rest { using protocol = Select<Send<int, End>, End>; };
//   using Ask = Select<Send<int, Named<Rest>>, Recv<int, Named<Rest>>>;
//
// A protocol that reaches one state from many places spells the state one
// time, so its type, its display text and the debug name of each type that
// names it grow with the protocol, and not with the tree of its paths.  The
// section on named states of fixy/session/Fold.h gives the rules: the
// protocol of a name is closed, no name reaches itself, and the dual, the
// composition and the erasure keep the names.  The structural operations see
// through the state, as they see through a VendorPinned, and a step resolves
// the name, so no handle stands at a named state.  A keyed label step stands
// before a name, not behind one (rule 6 of the section on branches and
// labels of fixy/session/Fold.h).
template <typename Name>
struct Named : Name::protocol {
    using name = Name;
    using protocol = typename Name::protocol;
};

// The core names no payload family of an extension.  Each payload family
// states its rule in the family of its own header (fixy/session/Registry.h,
// section Payload rules): the crash label in fixy/session/Crash.h, the
// keyed messages in fixy/session/Projection.h, the hand-off in
// fixy/session/Delegate.h, and the markers in fixy/session/Flow.h.

namespace detail {

template <VendorBackend V>
inline constexpr bool vendor_is_named_v = V != VendorBackend::None;

// A label number has the top bit clear (rule 8 of the section on branches
// and labels of fixy/session/Fold.h), so a number that sets it retires no
// label.
template <std::uint64_t Number>
inline constexpr bool retired_number_is_valid_v = Number < ::fixy::session::transition::label_word_bit;

// The oldest version is not after the current one (rule 1 of the section on
// versions of fixy/session/Fold.h).
template <::fixy::session::Versions V>
inline constexpr bool versions_are_ordered_v = V.oldest <= V.current;

}  // namespace detail

// ── The registry ─────────────────────────────────────────────────────
//
// Send is covariant in its payload and Recv contravariant, so the
// relation is closed under duality: the payload variance flips with the
// shape.  The vendor value is invariant.  An order on it that let a
// Portable protocol stand for a pinned one would not be closed under
// duality, because the dual of a pinned endpoint is pinned to the same
// vendor.  The mint admission, not refinement, decides which vendor a
// context runs.
//
// The registry is a root of families (fixy/session/Registry.h).  This
// header opens the family `core`, and two seals close its combinators and
// its payload rules.  A registration that a different header adds to this
// family makes the count differ at the first read of the family.  A
// second registration of a shape in a different family gives that shape
// two answers, so a query refuses it.

namespace combinators::core {

// A keyed Send is a Select of one branch, and a keyed Recv is an Offer of
// one branch (fixy/session/Fold.h, section on branches and labels).
inline constexpr ::fixy::session::transition::combinator send{
    .shape = ^^Send,
    .kind = ::fixy::session::transition::shape_kind::step,
    .direction = ::fixy::session::transition::polarity::output,
    .dual = ^^Recv,
    .payload_variance = ::fixy::session::transition::variance::covariant,
    .keyed_choice = ^^Select};

inline constexpr ::fixy::session::transition::combinator recv{.shape = ^^Recv,
                                                              .kind = ::fixy::session::transition::shape_kind::step,
                                                              .direction = ::fixy::session::transition::polarity::input,
                                                              .dual = ^^Send,
                                                              .payload_variance =
                                                                  ::fixy::session::transition::variance::contravariant,
                                                              .keyed_choice = ^^Offer};

// A choice and its dual name the same note template, so the dual of an
// Offer with a note is a Select with the same note, and duality is an
// involution on every registered combinator.
inline constexpr ::fixy::session::transition::combinator select{.shape = ^^Select,
                                                                .kind = ::fixy::session::transition::shape_kind::choice,
                                                                .direction =
                                                                    ::fixy::session::transition::polarity::output,
                                                                .dual = ^^Offer,
                                                                .annotation = ^^Sender};

inline constexpr ::fixy::session::transition::combinator offer{.shape = ^^Offer,
                                                               .kind = ::fixy::session::transition::shape_kind::choice,
                                                               .direction =
                                                                   ::fixy::session::transition::polarity::input,
                                                               .dual = ^^Select,
                                                               .annotation = ^^Sender};

inline constexpr ::fixy::session::transition::combinator loop{
    .shape = ^^Loop, .kind = ::fixy::session::transition::shape_kind::binder, .dual = ^^Loop};

inline constexpr ::fixy::session::transition::combinator loop_back{
    .shape = ^^Continue, .kind = ::fixy::session::transition::shape_kind::back, .dual = ^^Continue};

// The named binder and its back node keep their name under each fold that
// builds a type, so each is its own dual.
inline constexpr ::fixy::session::transition::combinator named_loop{
    .shape = ^^Rec, .kind = ::fixy::session::transition::shape_kind::binder, .dual = ^^Rec};

inline constexpr ::fixy::session::transition::combinator named_back{
    .shape = ^^Var, .kind = ::fixy::session::transition::shape_kind::back, .dual = ^^Var};

inline constexpr ::fixy::session::transition::combinator end{
    .shape = ^^End, .kind = ::fixy::session::transition::shape_kind::terminal, .dual = ^^End};

inline constexpr ::fixy::session::transition::combinator vendor_pinned{
    .shape = ^^VendorPinned,
    .kind = ::fixy::session::transition::shape_kind::wrapper,
    .dual = ^^VendorPinned,
    .value_variance = ::fixy::session::transition::variance::invariant,
    .value_admits = ^^detail::vendor_is_named_v};

inline constexpr ::fixy::session::transition::combinator retired{
    .shape = ^^Retired,
    .kind = ::fixy::session::transition::shape_kind::wrapper,
    .dual = ^^Retired,
    .value_variance = ::fixy::session::transition::variance::invariant,
    .value_admits = ^^detail::retired_number_is_valid_v,
    .retires_label = true};

inline constexpr ::fixy::session::transition::combinator versioned{
    .shape = ^^Versioned,
    .kind = ::fixy::session::transition::shape_kind::wrapper,
    .dual = ^^Versioned,
    .value_variance = ::fixy::session::transition::variance::invariant,
    .value_admits = ^^detail::versions_are_ordered_v,
    .declares_versions = true};

// The dual of a named state is the named state of the dual protocol, so the
// shape is its own dual (the section on named states of
// fixy/session/Fold.h).
inline constexpr ::fixy::session::transition::combinator named_state{
    .shape = ^^Named, .kind = ::fixy::session::transition::shape_kind::named, .dual = ^^Named};

inline constexpr ::fixy::session::transition::seal combinator_seal{.kind = ^^::fixy::session::transition::combinator,
                                                                   .count = 13};

// The core has no payload rule, and the seal states it: a rule that a
// different header adds to this family stops the build at the first read.
inline constexpr ::fixy::session::transition::seal payload_rule_seal{
    .kind = ^^::fixy::session::transition::payload_rule, .count = 0};

}  // namespace combinators::core

// The family of the Otherwise arm.
namespace combinators::otherwise {

// No endpoint sends the payload of the arm, and it is no label, so no word
// of the wire names the arm.
inline constexpr ::fixy::session::transition::payload_rule unknown_word{
    .shape = ^^UnknownWord, .is_sendable = false, .is_label = false};

inline constexpr ::fixy::session::transition::seal payload_rule_seal{
    .kind = ^^::fixy::session::transition::payload_rule, .count = 1};

}  // namespace combinators::otherwise

namespace detail {

inline constexpr std::meta::info protocol_registry = ^^::fixy::session::combinators;

inline constexpr std::string_view unregistered_prefix =
    "fixy::session::diagnostic [Protocol_Unregistered_Combinator]: ";
inline constexpr std::string_view incoherent_prefix = "fixy::session::diagnostic [Protocol_Incoherent_Registration]: ";

// The message of a refusal, as a string that the exception can take.  A
// message function gives a view of a static string, and GCC does not
// compare the address of such a string with a null pointer in a constant
// evaluation.  The string constructor of the exception makes that
// comparison, so the copy is built one character at a time, and no step
// compares that address.
[[nodiscard]] consteval std::string refusal_text(std::string_view message) {
    std::string text;
    for (const char character : message) {
        text.push_back(character);
    }
    return text;
}

inline constexpr std::string_view named_cycle_prefix = "fixy::session::diagnostic [Protocol_Named_State_Cycle]: ";

// The refusal of a protocol with a named state that reaches itself.  The
// walks of this layer follow the protocol of each name, so a cycle of names
// would not end, and each entry check states this refusal first.  A
// protocol with no named state costs one fold.  The text is built only for
// a refused protocol, and it is no static string.
consteval void require_acyclic_names(std::meta::info protocol) {
    const std::meta::info cycle = ::fixy::session::transition::first_named_cycle(protocol_registry, protocol);
    if (cycle == std::meta::info{}) return;
    std::string text = refusal_text(named_cycle_prefix);
    text += "the named state ";
    text += std::meta::display_string_of(cycle);
    text += " reaches itself through the protocols of the names.  A cycle of names is a recursion, and a recursion "
            "is a Loop with its Continue inside the protocol of one name.";
    ::foundation::reflect::refuse_at_compile_time(text, cycle);
}

// The refusal every walk states first.  The head of the protocol must be
// a registered combinator with a coherent registration.  Each refusal of
// this layer is a function at namespace scope that is not a template, so
// no translation unit can specialize it away.  A refusal throws, so the
// constant evaluation that asked stops, and the diagnostic prints the
// message of the refusal.
consteval void require_registered_head(std::meta::info protocol) {
    namespace tr = ::fixy::session::transition;
    require_acyclic_names(protocol);
    if (!tr::is_registered(protocol_registry, protocol)) {
        ::foundation::reflect::refuse_at_compile_time(
            refusal_text(tr::unregistered_message(unregistered_prefix, protocol)), protocol);
    }
    const auto checked = tr::check_combinator(protocol_registry, tr::shape_of(protocol));
    if (checked.reason != tr::incoherence::none) {
        ::foundation::reflect::refuse_at_compile_time(refusal_text(tr::incoherent_message(incoherent_prefix, checked)),
                                                      protocol);
    }
}

// ── The members of a node ────────────────────────────────────────────
//
// A reader of this layer reads a nested member of a combinator, such as
// `next` or `body`.  The member claims of a node state the value that
// its template arguments give to each such member, so an explicit
// specialization that lies about one is refused at the mint.  The list of
// members is pinned by test/fixy/test_session_node_members.cpp, which
// walks the members of each registered combinator.

inline constexpr std::string_view specialized_prefix = "fixy::session::diagnostic [Protocol_Specialized_Combinator]: ";

// The node reader of this layer.  It claims each member that a reader
// reads, by the kind of the registration of the node: message_type and
// next of a step, or delegated_proto and next of a step whose payload is a
// protocol (a delegation head), body of a binder (a Loop), body and name of
// a named binder (a Rec), name of a named back node (a Var), next of a
// marker (a Commit), protocol and vendor_backend of a wrapper (a pin), or
// protocol and retired_number of a wrapper that retires a label number (a
// Retired), which also derives from the protocol that it wraps, name and protocol of
// a named state, which also derives from its protocol, and branch_count,
// branches_tuple and the sender of an input choice (an Offer) of a choice.
// A terminal and a back node with no name hold no member.  The
// children are each node that a handle can step to: the next step, each
// branch of a choice (the crash branches among them), the body of a loop,
// the protocol under a pin, the protocol of a named state, and the protocol
// that a delegation head carries.  The payload of a step is a child too, so the members of a
// crash label and of a keyed message are claimed.  The reader puts each
// claim, base and child on the stacks of `result`, which its caller owns.
consteval void session_node_members(std::meta::info type, ::fixy::session::transition::node_members& result) {
    namespace tr = ::fixy::session::transition;
    using tr::member_claim;
    // A payload whose rule names its members is read by those members too,
    // as the peer of a crash label, and the peer, label and payload of a
    // keyed message.  A type whose shape is a combinator is no payload.
    const bool is_payload_family = std::meta::is_type(type) && std::meta::has_template_arguments(type)
                                && (std::meta::is_class_type(type) || std::meta::is_union_type(type))
                                && !tr::lookup_combinator(protocol_registry, tr::shape_of(type)).is_found;
    if (is_payload_family) {
        const tr::payload_lookup rule = tr::lookup_payload_rule(protocol_registry, type);
        if (!rule.is_found || rule.entry.member_names.empty()) return;
        const tr::static_run<std::meta::info> argument = tr::template_arguments_run(type);
        result.is_node = true;
        for (std::size_t place = 0; place < rule.entry.member_names.size() && place < argument.size(); ++place)
            tr::push(result.claims, member_claim{rule.entry.member_names[place], argument[place]});
        return;
    }
    const tr::node view = tr::decompose(protocol_registry, type);
    if (!view.is_registered) return;
    result.is_node = true;
    const tr::shape_kind kind = view.entry.kind;
    if (kind == tr::shape_kind::step) {
        tr::push(result.claims,
                 member_claim{view.entry.payload_is_protocol ? "delegated_proto" : "message_type", view.payload});
        tr::push(result.claims, member_claim{"next", view.next});
    } else if (kind == tr::shape_kind::binder) {
        tr::push(result.claims, member_claim{"body", view.next});
        if (view.binder_name != std::meta::info{}) tr::push(result.claims, member_claim{"name", view.binder_name});
    } else if (kind == tr::shape_kind::back) {
        if (view.binder_name != std::meta::info{}) tr::push(result.claims, member_claim{"name", view.binder_name});
    } else if (kind == tr::shape_kind::marker) {
        tr::push(result.claims, member_claim{"next", view.next});
    } else if (kind == tr::shape_kind::wrapper) {
        tr::push(result.claims, member_claim{"protocol", view.next});
        const char* const value_member = view.entry.retires_label     ? "retired_number"
                                       : view.entry.declares_versions ? "versions"
                                                                      : "vendor_backend";
        tr::push(result.claims, member_claim{value_member, view.value});
        tr::push(result.bases, view.next);
    } else if (kind == tr::shape_kind::named) {
        tr::push(result.claims, member_claim{"name", view.name});
        tr::push(result.claims, member_claim{"protocol", view.next});
        tr::push(result.bases, view.next);
    } else if (kind == tr::shape_kind::choice) {
        tr::push(result.claims, member_claim{"branch_count", std::meta::reflect_constant(view.branches.size())});
        tr::push(result.claims, member_claim{"branches_tuple", std::meta::substitute(^^std::tuple, view.branches)});
        if (view.entry.direction == tr::polarity::input) {
            const std::meta::info sender = view.note_role == std::meta::info{} ? ^^AnonymousPeer : view.note_role;
            tr::push(result.claims, member_claim{"sender", sender});
        }
    }
    if (view.payload != std::meta::info{}) tr::push(result.children, view.payload);
    if (view.next != std::meta::info{}) tr::push(result.children, view.next);
    for (const std::meta::info branch : view.branches)
        tr::push(result.children, branch);
}

// True when the members of the node `type` and of each node below it agree
// with their arguments.  It reads the children through the concept below,
// so the compiler keeps the answer for each node type, and a node that
// many protocols share is read one time in a translation unit.  A loop
// and its unfolding share each node of the loop.  Complexity: linear in
// the distinct node types, times their members.
[[nodiscard]] consteval bool members_agree_below(std::meta::info type);

// The answer of members_agree_below for one node type.  It is a concept,
// so no translation unit can specialize the answer.
template <typename Node>
concept MembersAgreeBelow = members_agree_below(^^Node);

[[nodiscard]] consteval bool members_agree_below(std::meta::info type) {
    namespace tr = ::fixy::session::transition;
    const std::meta::info node_type = std::meta::dealias(type);
    tr::node_members view{};
    session_node_members(node_type, view);
    if (!view.is_node) return true;
    if (!tr::members_agree(node_type, view)) return false;
    for (std::size_t place = 0; place < view.children.top; ++place) {
        const std::meta::info child = std::meta::dealias(view.children.items[place]);
        if (!std::meta::extract<bool>(std::meta::substitute(^^MembersAgreeBelow, {child}))) return false;
    }
    return true;
}

// The refusal of a protocol with a node whose members lie.  The refusal
// throws, so no constant evaluation reads the answer after it.  The
// answer is true, so a gate that holds this clause adds no second error
// to the refusal.  The kept answer of each node type comes first.  Only a
// protocol that has a node whose members lie walks the tree again, to
// name the first such node.
consteval bool require_agreeing_members(std::meta::info protocol) {
    namespace tr = ::fixy::session::transition;
    require_acyclic_names(protocol);
    if (std::meta::extract<bool>(std::meta::substitute(^^MembersAgreeBelow, {std::meta::dealias(protocol)}))) {
        return true;
    }
    const std::meta::info disagreeing = tr::first_disagreeing_node(&session_node_members, protocol);
    if (disagreeing != std::meta::info{}) {
        ::foundation::reflect::refuse_at_compile_time(
            refusal_text(tr::disagreeing_message(specialized_prefix, disagreeing)), disagreeing);
    }
    return true;
}

// The spine of a protocol, as two questions about each node and each node
// below it on the spine: the next node and each branch.  A payload and a
// value are not nodes.  first_unregistered and first_incoherent of
// fixy/session/Fold.h ask the same two questions, and they
// name the node that fails.  The two functions here read the children
// through a concept, so the compiler keeps the answer for each node type,
// as members_agree_below does.  Complexity: linear in the distinct node
// types of the spine.
[[nodiscard]] consteval bool spine_registered_below(std::meta::info type);
[[nodiscard]] consteval bool spine_coherent_below(std::meta::info type);

template <typename Node>
concept SpineRegisteredBelow = spine_registered_below(^^Node);

template <typename Node>
concept SpineCoherentBelow = spine_coherent_below(^^Node);

// True when each node of the spine is a registered combinator.
[[nodiscard]] consteval bool spine_registered_below(std::meta::info type) {
    const ::fixy::session::transition::node view = ::fixy::session::transition::decompose(protocol_registry, type);
    if (!view.is_registered) return false;
    if (view.next != std::meta::info{}
        && !std::meta::extract<bool>(std::meta::substitute(^^SpineRegisteredBelow, {view.next}))) {
        return false;
    }
    for (const std::meta::info branch : view.branches) {
        if (!std::meta::extract<bool>(std::meta::substitute(^^SpineRegisteredBelow, {branch}))) return false;
    }
    return true;
}

// True when the registration of each registered node of the spine is
// coherent.  An unregistered node is no incoherence, as in
// first_incoherent.
[[nodiscard]] consteval bool spine_coherent_below(std::meta::info type) {
    namespace tr = ::fixy::session::transition;
    const tr::node view = tr::decompose(protocol_registry, type);
    if (!view.is_registered) return true;
    if (tr::check_combinator(protocol_registry, view.entry.shape).reason != tr::incoherence::none) return false;
    if (view.next != std::meta::info{}
        && !std::meta::extract<bool>(std::meta::substitute(^^SpineCoherentBelow, {view.next}))) {
        return false;
    }
    for (const std::meta::info branch : view.branches) {
        if (!std::meta::extract<bool>(std::meta::substitute(^^SpineCoherentBelow, {branch}))) return false;
    }
    return true;
}

// The refusal of every walk that reads the children of a node.  Each node
// of the spine of the protocol must be registered, and the message names
// the first one that is not.  A payload and a value are not nodes.  Then
// each node must keep the members that its arguments give.  The answer is
// true, because each refusal throws.  The kept answer of each node type
// comes first, and only a spine with an unregistered node walks again to
// name it.
consteval bool require_registered_spine(std::meta::info protocol) {
    namespace tr = ::fixy::session::transition;
    require_acyclic_names(protocol);
    if (!std::meta::extract<bool>(std::meta::substitute(^^SpineRegisteredBelow, {std::meta::dealias(protocol)}))) {
        const std::meta::info missing = tr::first_unregistered(protocol_registry, protocol);
        if (missing != std::meta::info{}) {
            ::foundation::reflect::refuse_at_compile_time(
                refusal_text(tr::unregistered_message(unregistered_prefix, missing)), missing);
        }
    }
    require_registered_head(protocol);
    return require_agreeing_members(protocol);
}

// The recognizer of every shape trait.  It is a function over
// reflections, not a template, so no specialization reaches it.
[[nodiscard]] consteval bool head_is(std::meta::info type, std::meta::info shape) {
    return ::fixy::session::transition::head_shape(protocol_registry, type) == shape;
}

}  // namespace detail

// ── Loop context ─────────────────────────────────────────────────────
//
// A handle carries a loop context, which has one of three forms:
//
//   void                             outside a loop
//   Loop<Body>                       after the first step of a loop
//   LoopFrame<Loop, EntryPS, Brand>  a loop context with a part more: the
//                                    permission set that the loop starts
//                                    with and that each iteration must give
//                                    back, the brand that an owning entry
//                                    point lends to a body, or the two
//
// One function over reflections reads each form and refuses every other
// type, and the aliases below splice its answer.  An alias and a function
// that is not a template take no specialization, so no program can send
// Continue to a body that the loop does not hold.  The body comes from the
// template argument of the Loop, never from a member, so a specialization
// of Loop cannot change it either.

namespace detail {

// The loop context with a part more than void or a Loop.  LoopType is void
// or a Loop.  EntryPS is void or the set that the loop starts with, and it
// needs a Loop.  Brand is void or the brand of an owning entry point
// (fixy/session/Admission.h states what the brand closes).  A frame holds
// a set or a brand, so each context has one spelling, and a context holds
// one brand at most.  Each part is read from its template arguments, so
// the frame has no member.
template <typename LoopType, typename EntryPS, typename Brand>
struct LoopFrame {};

// The parts of a frame, by their position in its template arguments.
enum class frame_part : std::uint8_t {
    loop = 0,
    entry_set = 1,
    brand = 2
};

// Called during constant evaluation only for a loop context of no known
// form, so the call is the diagnostic.
void a_loop_context_has_no_known_form() noexcept;

[[nodiscard]] consteval bool is_instance_of(std::meta::info type, std::meta::info family) {
    return ::fixy::session::transition::shape_of(type) == family;
}

// True for a binder that a loop context holds: a Loop or a Rec.
[[nodiscard]] consteval bool is_loop_binder(std::meta::info type) {
    return is_instance_of(type, ^^Loop) || is_instance_of(type, ^^Rec);
}

// One part of a frame whose form is known.  A frame with no set and no
// brand, a set with no Loop, and a loop part that is not a Loop or void are
// refused.
[[nodiscard]] consteval std::meta::info frame_part_of(std::meta::info frame, frame_part part) {
    const auto arguments = std::meta::template_arguments_of(frame);
    const std::meta::info loop = std::meta::dealias(arguments[0]);
    const std::meta::info entry_set = std::meta::dealias(arguments[1]);
    const std::meta::info brand = std::meta::dealias(arguments[2]);
    const bool is_loop_part_known = loop == ^^void || is_loop_binder(loop);
    const bool has_a_part = entry_set != ^^void || brand != ^^void;
    const bool is_set_in_a_loop = entry_set == ^^void || loop != ^^void;
    if (!is_loop_part_known || !has_a_part || !is_set_in_a_loop) a_loop_context_has_no_known_form();
    switch (part) {
        case frame_part::loop:
            return loop;
        case frame_part::entry_set:
            return entry_set;
        case frame_part::brand:
            return brand;
        default:
            break;
    }
    a_loop_context_has_no_known_form();
    return ^^void;
}

// The loop context of the three parts, in its one spelling: the Loop or
// void alone when the context has no set and no brand.
[[nodiscard]] consteval std::meta::info loop_ctx_of_parts(std::meta::info loop, std::meta::info entry_set,
                                                          std::meta::info brand) {
    const bool has_a_part = (entry_set != ^^void) || (brand != ^^void);
    if (!has_a_part) return loop;
    return std::meta::substitute(^^LoopFrame, {loop, entry_set, brand});
}

// The Loop that an inner loop context stands for, or void for void.  An
// inner context has no brand.  Any other type is refused.
[[nodiscard]] consteval std::meta::info loop_of_inner(std::meta::info inner) {
    const std::meta::info type = std::meta::dealias(inner);
    if (type == ^^void || is_loop_binder(type)) return type;
    if (is_instance_of(type, ^^LoopFrame) && frame_part_of(type, frame_part::brand) == ^^void)
        return frame_part_of(type, frame_part::loop);
    a_loop_context_has_no_known_form();
    return ^^void;
}

// The inner loop context: void, a Loop or a frame, with the brand taken
// away.
[[nodiscard]] consteval std::meta::info inner_loop_ctx_of(std::meta::info loop_ctx) {
    const std::meta::info type = std::meta::dealias(loop_ctx);
    if (is_instance_of(type, ^^LoopFrame)) {
        return loop_ctx_of_parts(frame_part_of(type, frame_part::loop), frame_part_of(type, frame_part::entry_set),
                                 ^^void);
    }
    static_cast<void>(loop_of_inner(type));
    return type;
}

// The brand of a loop context, or void for a context with no brand.
[[nodiscard]] consteval std::meta::info brand_of(std::meta::info loop_ctx) {
    const std::meta::info type = std::meta::dealias(loop_ctx);
    if (is_instance_of(type, ^^LoopFrame)) return frame_part_of(type, frame_part::brand);
    return ^^void;
}

// True for the context of a brand outside each loop: a frame with a brand
// and no other part.
[[nodiscard]] consteval bool is_brand_alone(std::meta::info loop_ctx) {
    const bool has_a_brand = brand_of(loop_ctx) != ^^void;
    return has_a_brand && inner_loop_ctx_of(loop_ctx) == ^^void;
}

// The loop context with its inner context replaced.  The brand stays with
// the new inner context.
[[nodiscard]] consteval std::meta::info rebind_inner_loop_ctx(std::meta::info loop_ctx, std::meta::info new_inner) {
    static_cast<void>(inner_loop_ctx_of(loop_ctx));
    const std::meta::info inner = std::meta::dealias(new_inner);
    const std::meta::info loop = loop_of_inner(inner);
    const std::meta::info entry_set =
        is_instance_of(inner, ^^LoopFrame) ? frame_part_of(inner, frame_part::entry_set) : ^^void;
    return loop_ctx_of_parts(loop, entry_set, brand_of(loop_ctx));
}

// The loop context InnerLoopCtx with the brand Brand.
template <typename Brand, typename InnerLoopCtx = void>
using brand_ctx_t = [:rebind_inner_loop_ctx(^^LoopFrame<void, void, Brand>, ^^InnerLoopCtx):];

// The body of the loop that a loop context, a Loop or a Rec stands for: the
// next node of the kept node of the Loop, which is its template argument.  A
// Rec gives its body with each Var of its name replaced by the Rec
// (named_unfold_of of fixy/session/Fold.h), so the handle enters the Rec
// again at such a Var, and a Var of an outer Rec in an inner loop becomes
// that outer Rec.  A Continue stays, and the loop context binds it.
[[nodiscard]] consteval std::meta::info loop_body_of(std::meta::info loop_ctx) {
    const std::meta::info loop = loop_of_inner(inner_loop_ctx_of(loop_ctx));
    if (loop == ^^void) a_loop_context_has_no_known_form();
    return ::fixy::session::transition::named_unfold_of(protocol_registry, loop);
}

template <typename LoopCtx>
using loop_body_t = [:loop_body_of(^^LoopCtx):];

// True for a loop context that a handle can close: a Loop or a Rec alone,
// with no entry set and no brand.  An entry set must come back at the end of
// the iteration, and a brand belongs to the body that owns the session, so a
// frame stays open.
[[nodiscard]] consteval bool is_closable_loop_ctx(std::meta::info loop_ctx) {
    return is_loop_binder(std::meta::dealias(loop_ctx));
}

// The protocol of a position in the loop context: each Continue that binds
// the loop of the context becomes that loop, so the protocol states the whole
// rest of the session with no loop context.  A Continue of an inner binder
// stays, because the binder stands in the protocol.  The handle already
// replaced each Var of an enclosing Rec by the Rec when it entered it
// (loop_body_of), so no Var of the context stays.
[[nodiscard]] consteval std::meta::info closed_position_of(std::meta::info position, std::meta::info loop_ctx) {
    const std::meta::info loop = std::meta::dealias(loop_ctx);
    const ::fixy::session::transition::node view = ::fixy::session::transition::decompose(protocol_registry, loop);
    return ::fixy::session::transition::fold(
        protocol_registry, position,
        ::fixy::session::transition::unfold_algebra{protocol_registry, loop, view.binder_name}, 0);
}

template <typename Position, typename LoopCtx>
using closed_position_t = [:closed_position_of(^^Position, ^^LoopCtx):];

}  // namespace detail

template <typename LoopCtx>
using session_loop_ctx_inner_t = [:detail::inner_loop_ctx_of(^^LoopCtx):];

template <typename LoopCtx, typename NewInnerLoopCtx>
using session_loop_ctx_rebind_inner_t = [:detail::rebind_inner_loop_ctx(^^LoopCtx, ^^NewInnerLoopCtx):];

// ── Shape traits ─────────────────────────────────────────────────────
//
// A recognizer compares the head shape of P, under its registered
// wrappers and named states, with one combinator.  It needs no registration of P, so it
// answers false for a type that is not a protocol.

template <typename P>
using is_send = std::bool_constant<detail::head_is(^^P, ^^Send)>;

template <typename P>
using is_recv = std::bool_constant<detail::head_is(^^P, ^^Recv)>;

template <typename P>
using is_select = std::bool_constant<detail::head_is(^^P, ^^Select)>;

template <typename P>
using is_offer = std::bool_constant<detail::head_is(^^P, ^^Offer)>;

template <typename P>
using is_loop = std::bool_constant<detail::head_is(^^P, ^^Loop)>;

template <typename P>
using is_end = std::bool_constant<detail::head_is(^^P, ^^End)>;

template <typename P>
using is_continue = std::bool_constant<detail::head_is(^^P, ^^Continue)>;

template <typename P>
concept is_send_v = detail::head_is(^^P, ^^Send);
template <typename P>
concept is_recv_v = detail::head_is(^^P, ^^Recv);
template <typename P>
concept is_select_v = detail::head_is(^^P, ^^Select);
template <typename P>
concept is_offer_v = detail::head_is(^^P, ^^Offer);
template <typename P>
concept is_loop_v = detail::head_is(^^P, ^^Loop);
template <typename P>
concept is_rec_v = detail::head_is(^^P, ^^Rec);
template <typename P>
concept is_end_v = detail::head_is(^^P, ^^End);
template <typename P>
concept is_continue_v = detail::head_is(^^P, ^^Continue);

namespace detail {

// The vendor of a VendorPinned at the head of P, and the protocol under
// it.  Every other protocol is Portable, and it is its own protocol.
template <typename P>
struct vendor_view : std::false_type {
    using protocol = P;
    static constexpr VendorBackend vendor_backend = VendorBackend::Portable;
};
template <VendorBackend V, typename P>
struct vendor_view<VendorPinned<V, P>> : std::true_type {
    using protocol = P;
    static constexpr VendorBackend vendor_backend = V;
};

}  // namespace detail

template <typename P>
using is_vendor_pinned = detail::vendor_view<P>;
template <typename P>
concept is_vendor_pinned_v = detail::vendor_view<P>::value;
template <typename P>
inline constexpr VendorBackend protocol_vendor_v = detail::vendor_view<P>::vendor_backend;
template <typename P>
using protocol_inner_t = typename detail::vendor_view<P>::protocol;

// True when P is a named state at its head, with no wrapper above it.  The
// protocol of the state is read through the registry, from the member of its
// name, so a specialization of Named that lies about its member does not
// change it.
template <typename P>
concept is_named_state_v = detail::is_instance_of(^^P, ^^Named);

template <typename P>
    requires is_named_state_v<P>
using named_state_protocol_t = [:transition::decompose(detail::protocol_registry, ^^P).next:];

// True when P is a Retired at its head.  The protocol under it is read
// through the registry, as the protocol of a named state is.
template <typename P>
concept is_retired_v = detail::is_instance_of(^^P, ^^Retired);

template <typename P>
    requires is_retired_v<P>
using retired_protocol_t = [:transition::decompose(detail::protocol_registry, ^^P).next:];

// True when P declares its versions at its root.
template <typename P>
concept is_versioned_v = detail::is_instance_of(^^P, ^^Versioned);

// The versions that the root of P declares.
template <typename P>
    requires is_versioned_v<P>
inline constexpr ::fixy::session::Versions versions_of_v = transition::versions_of(detail::protocol_registry, ^^P);

// True when V is among the versions that P speaks.
template <typename P, std::uint32_t V>
concept speaks_version_v = is_versioned_v<P> && versions_of_v<P>.oldest <= V && V <= versions_of_v<P>.current;

namespace detail {

// The protocol of one version, behind the constraint on the version.  A
// class template carries the constraint, so a version that P does not speak
// fails at the constraint, and no declaration that names the alias fails a
// second time.
template <typename P, std::uint32_t V>
    requires speaks_version_v<P, V>
struct protocol_at_version {
    using type = [:transition::at_version_of(protocol_registry, ^^P, V):];
};

}  // namespace detail

// The protocol of version V of P: each choice keeps the branches whose label
// V has, and the Versioned at the root goes (the section on versions of
// fixy/session/Fold.h).  A version that P does not speak has no protocol.
template <typename P, std::uint32_t V>
using at_version_t = typename detail::protocol_at_version<P, V>::type;

// A Send or a Recv whose payload names a label key, a PeerMsg or a
// Labelled.  Outside a choice it is the Select or the Offer of that one
// branch.  Its message is the label word below, and then the value of its
// payload when the payload is not void (fixy/session/Transport.h).
template <typename P>
concept is_keyed_step_v = ::fixy::session::transition::is_keyed_step_type(detail::protocol_registry, ^^P);

namespace detail {

// The label word that a keyed step sends or expects.  The handle reads
// this function and not step_wire_word_v, so a specialization of the
// public spelling changes only what its author reads, never the wire.
[[nodiscard]] consteval LabelWord step_wire_word_of(std::meta::info step) {
    return ::fixy::session::transition::wire_word_of_step(protocol_registry, step).value;
}

}  // namespace detail

template <typename P>
    requires is_keyed_step_v<P>
inline constexpr LabelWord step_wire_word_v = detail::step_wire_word_of(^^P);

// A protocol head is a position a handle can occupy.  Loop is the one
// non-head: the factory unrolls it and positions the handle at the body.
template <typename P>
concept is_head_v = !detail::head_is(^^P, ^^Loop);

// ── Terminality ──────────────────────────────────────────────────────
//
// The positions where a handle can be destroyed without a consume: a
// terminal combinator, under any wrappers.

namespace detail {

// A function at namespace scope that is not a template, so no
// translation unit can specialize the answer.
[[nodiscard]] consteval bool terminal_state_of(std::meta::info protocol) {
    require_registered_head(protocol);
    return ::fixy::session::transition::fold(protocol_registry, protocol,
                                             ::fixy::session::transition::terminal_algebra{}, 0);
}

}  // namespace detail

template <typename P>
using is_terminal_state = std::bool_constant<detail::terminal_state_of(^^P)>;

template <typename P>
concept is_terminal_state_v = detail::terminal_state_of(^^P);

// ── Empty choices ────────────────────────────────────────────────────
//
// A Select or an Offer with no label branch is not well-formed.  An
// empty Select has no branch to pick, and an empty Offer has no label
// the peer can send, so a handle there is stuck.  Under the branch rule
// an empty Select also refines every larger Select, and a substitute of
// that type never sends, so the session deadlocks.  is_well_formed
// therefore refuses it, and subtyping refuses it as an operand.
//
// This trait names the fault on its own, so handle construction can
// give it a specific diagnostic before the general one.  The walk
// covers the whole spine, because a handle reaches every position
// eventually.  A refusal at the top level only would let the misuse
// surface at the dead-end operation instead of at construction.  A
// delegated protocol becomes a session of its own, where an empty choice
// leaves its holder stuck, so the walk looks into it too (the payload
// kind of the delegation heads in the registry).

namespace detail {

// A function at namespace scope that is not a template, so no
// translation unit can specialize the answer.
[[nodiscard]] consteval bool empty_choice_of(std::meta::info protocol) {
    require_registered_spine(protocol);
    return ::fixy::session::transition::fold(protocol_registry, protocol,
                                             ::fixy::session::transition::empty_choice_algebra{protocol_registry}, 0);
}

}  // namespace detail

template <typename P>
using is_empty_choice = std::bool_constant<detail::empty_choice_of(^^P)>;

template <typename P>
concept is_empty_choice_v = detail::empty_choice_of(^^P);

// ── Duality ──────────────────────────────────────────────────────────

namespace detail {

// A function at namespace scope that is not a template, so no
// translation unit can specialize the dual of a protocol.
[[nodiscard]] consteval std::meta::info dual_type_of(std::meta::info protocol) {
    require_registered_spine(protocol);
    return ::fixy::session::transition::fold(protocol_registry, protocol,
                                             ::fixy::session::transition::dual_algebra{protocol_registry}, 0);
}

template <typename P>
struct dual_view {
    using type = typename[:dual_type_of(^^P):];
};

}  // namespace detail

template <typename P>
using dual_of = detail::dual_view<P>;

template <typename P>
using dual_of_t = typename detail::dual_view<P>::type;

// ── The canonical spelling ───────────────────────────────────────────
//
// A keyed Send and the Select of that one branch are one type, and so are
// a keyed Recv and the Offer of that one branch with the note of its
// sender.  canonical_t writes each such choice as its step, and it reads each
// named binder by position (binders_by_position_t), so two spellings of one
// protocol have one canonical spelling.
//
// binders_by_position_t names each Rec by its depth among the Rec above it,
// and each Var by the depth of its binder (the de Bruijn level).  Two
// protocols that differ only in the names of their binders are one protocol,
// so each comparison and each digest of a protocol reads this spelling, and
// a rename of a binder changes neither.  The diagnostics keep the names.

namespace detail {

template <typename P>
struct canonical_of;

template <typename P>
struct binders_by_position_of {
    using type = typename [:::fixy::session::transition::binders_by_position(protocol_registry, ^^P):];
};

}  // namespace detail

template <typename P>
using canonical_t = typename detail::canonical_of<P>::type;

template <typename P>
using binders_by_position_t = typename detail::binders_by_position_of<P>::type;

namespace detail {

// A node that the registry does not know keeps its spelling.
template <typename P>
consteval std::meta::info canonical_type_of() {
    return ::fixy::session::transition::fold(protocol_registry, ^^binders_by_position_t<P>,
                                             ::fixy::session::transition::canonical_algebra{protocol_registry}, 0);
}

template <typename P>
struct canonical_of {
    using type = typename[:canonical_type_of<P>():];
};

}  // namespace detail

// The two endpoints of one channel must be duals, or the guarantee of
// deadlock freedom does not hold.
//
// The test asks for duality in both directions.  A channel pair has no
// primary side, so the answer must not depend on the order of the
// arguments.  Coherence makes duality an involution on each registered
// combinator, so the two directions agree.  The test compares canonical
// spellings, so a keyed step faces the choice of that one branch.
template <typename P1, typename P2>
concept is_dual_v = std::is_same_v<canonical_t<dual_of_t<P1>>, canonical_t<P2>>
                 && std::is_same_v<canonical_t<dual_of_t<P2>>, canonical_t<P1>>;

template <typename P1, typename P2>
consteval void ensure_dual() noexcept {
    static_assert(is_dual_v<P1, P2>, "fixy::session::diagnostic [Dual_Mismatch]: "
                                     "ensure_dual<P1, P2>(): the two endpoint protocols are NOT "
                                     "structural duals.  The Send of one side must face a Recv of the "
                                     "other side, a Select must face an Offer, Loop faces Loop, End "
                                     "faces End and Continue faces Continue.  Compare dual_of_t<P1> "
                                     "with P2: they must be the same type.  Without this duality the "
                                     "guarantee of deadlock freedom does NOT hold, and a runtime hang "
                                     "or a wrong reading of the transport bytes can occur.  Usual "
                                     "causes: (a) one side has a Send or Recv step that the other side "
                                     "does not have, (b) a Select faces a Select, or an Offer faces an "
                                     "Offer, (c) the branches of a Select and an Offer pair are not "
                                     "duals position by position.");
}

// ── Composition ──────────────────────────────────────────────────────
//
// Sequential composition replaces each End in P with Q.  Continue stays,
// because it marks a loop-back and not a protocol end, and it resolves
// against the LoopCtx when the handle steps.
//
// A Continue in Q that no Loop of Q binds names a Loop of the context.
// Where an End of P stands under a Loop of P, composition would put that
// Continue under the Loop of P, and the Continue would bind it: the
// substitution captures it.  Composition with a bare Continue would then
// turn each exit of a loop into a loop-back, and the protocol could
// never end.  Composition refuses that capture.  Without capture it
// keeps terminability: when P and Q can end from each position, so can
// the result.  fixy/session/Fold.h states the probe.

namespace detail {

// True when Q holds a Continue that no Loop of Q binds.  It is one
// constant per suffix, so a composition that reads it at each level of P
// computes it once.
template <typename Q>
inline constexpr bool suffix_is_open_v = ::fixy::session::transition::has_open_back(protocol_registry, ^^Q);

// True when composition of Q into P puts an open Continue of Q under a
// Loop of P.  The probe of P runs only for an open suffix.
template <typename P, typename Q>
consteval bool composition_captures() {
    if constexpr (!suffix_is_open_v<Q>) {
        return false;
    } else {
        return ::fixy::session::transition::has_bound_terminal(protocol_registry, ^^P);
    }
}

template <typename P, typename Q>
consteval std::meta::info compose_type_of() {
    require_registered_spine(^^P);
    return ::fixy::session::transition::fold(protocol_registry, ^^P,
                                             ::fixy::session::transition::compose_algebra{protocol_registry, ^^Q}, 0);
}

template <typename P, typename Q>
struct compose_view {
private:
    static constexpr bool captures = composition_captures<P, Q>();
    static_assert(!captures,
                  "fixy::session::diagnostic [Compose_Captures_Continue]: compose_t<P, Q>: Q holds a Continue "
                  "that no Loop of Q binds, and an End of P that the composition replaces stands under a Loop of "
                  "P.  The Continue would bind that Loop, so the composed protocol would loop where P ends, and "
                  "it could lose every exit.  Put the Loop that the Continue means inside Q, or compose where no "
                  "Loop of P stands above the End.");

public:
    using type = typename[:captures ? ^^void : compose_type_of<P, Q>():];
};

}  // namespace detail

template <typename P, typename Q>
using compose = detail::compose_view<P, Q>;

template <typename P, typename Q>
using compose_t = typename detail::compose_view<P, Q>::type;

// Composition at one branch.  The walk passes the steps, binders,
// wrappers and markers at the head of P, and at the first Select or
// Offer it composes Q into branch I alone.  The other branches do not
// change.  Uniform composition, which appends Q to every branch, is
// compose_t.

namespace detail {

template <typename P>
consteval ::fixy::session::transition::shape_kind spine_stop_kind() {
    return ::fixy::session::transition::first_stop_of_spine(protocol_registry, ^^P).entry.kind;
}

template <typename P>
consteval std::size_t spine_branch_count() {
    return ::fixy::session::transition::first_stop_of_spine(protocol_registry, ^^P).branches.size();
}

// True when composition of Q into branch I of the first choice of P puts
// an open Continue of Q under a Loop of P.  The Loops above the choice on
// the spine of P count, and so do the Loops inside the branch.
template <typename P, std::size_t I, typename Q>
consteval bool branch_composition_captures() {
    if constexpr (!suffix_is_open_v<Q>) {
        return false;
    } else {
        const ::fixy::session::transition::node stop =
            ::fixy::session::transition::first_stop_of_spine(protocol_registry, ^^P);
        if (stop.entry.kind != ::fixy::session::transition::shape_kind::choice || I >= stop.branches.size()) {
            return false;
        }
        return ::fixy::session::transition::has_bound_terminal(
            protocol_registry, stop.branches[I],
            ::fixy::session::transition::binders_above_first_stop(protocol_registry, ^^P));
    }
}

template <typename P, std::size_t I, typename Q>
consteval std::meta::info compose_at_branch_type_of() {
    return ::fixy::session::transition::fold(
        protocol_registry, ^^P, ::fixy::session::transition::compose_at_choice_algebra{protocol_registry, I, ^^Q}, 0);
}

template <typename P, std::size_t I, typename Q>
struct compose_at_branch_view {
private:
    static consteval bool check() { return require_registered_spine(^^P); }
    static constexpr bool is_head_checked = check();
    static constexpr ::fixy::session::transition::shape_kind stop = spine_stop_kind<P>();
    static constexpr bool reaches_choice = stop == ::fixy::session::transition::shape_kind::choice;
    static constexpr bool reaches_back = stop == ::fixy::session::transition::shape_kind::back;
    static constexpr bool index_fits = !reaches_choice || I < spine_branch_count<P>();
    static constexpr bool captures = branch_composition_captures<P, I, Q>();

    static_assert(reaches_choice || reaches_back,
                  "fixy::session::diagnostic [Branch_Compose_No_Choice]: "
                  "compose_at_branch_t<P, I, Q>: the walk along the spine of P reached a terminal and found "
                  "no Select<Bs...> or Offer<Bs...> to compose at.  Composition at one branch needs a choice "
                  "combinator on the spine of P, under its Send, Recv, Loop and VendorPinned nodes.  For "
                  "uniform composition, where each End becomes Q, use compose_t<P, Q>.");
    static_assert(!reaches_back, "fixy::session::diagnostic [Branch_Compose_No_Choice]: "
                                 "compose_at_branch_t<P, I, Q>: the walk along the spine of P reached "
                                 "Continue and found no Select or Offer.  Continue is a loop-back "
                                 "marker, not a choice point.");
    static_assert(index_fits, "fixy::session::diagnostic [Branch_Compose_Index_Out_Of_Range]: "
                              "compose_at_branch_t<P, I, Q>: the branch index I is out of range for the "
                              "first Select or Offer on the spine of P.  The count of branches does not "
                              "include the Sender<Role> note: an Offer<Sender<R>, B0, B1> has 2 branches, "
                              "not 3.");
    static_assert(!captures,
                  "fixy::session::diagnostic [Compose_Captures_Continue]: compose_at_branch_t<P, I, Q>: Q holds "
                  "a Continue that no Loop of Q binds, and an End of branch I stands under a Loop of P, on the "
                  "spine above the choice or inside the branch.  The Continue would bind that Loop, so the "
                  "branch would loop where it ends.  Put the Loop that the Continue means inside Q.");

public:
    using type =
        typename[:is_head_checked && reaches_choice && index_fits && !captures ? compose_at_branch_type_of<P, I, Q>()
                                                                               : ^^void:];
};

}  // namespace detail

template <typename P, std::size_t I, typename Q>
using compose_at_branch = detail::compose_at_branch_view<P, I, Q>;

template <typename P, std::size_t I, typename Q>
using compose_at_branch_t = typename detail::compose_at_branch_view<P, I, Q>::type;

// ── Well-formedness ──────────────────────────────────────────────────
//
// A protocol is well-formed when:
//
//   1. each Continue has an enclosing Loop, and a step or a choice lies
//      between the two.  A Continue with no Loop above it has no state
//      to loop back to, and a Continue with nothing before it inside
//      its Loop unfolds for ever;
//   2. no Loop body is a terminal state.  A Loop over a terminal never
//      reaches its Continue;
//   3. no Send sends a payload that a payload registration marks as not
//      sendable;
//   4. no VendorPinned names VendorBackend::None;
//   5. each Select and each Offer has a label branch or more, puts its
//      label branches before each branch that is no label, matches each
//      branch uniquely, names a label key on each label branch or on
//      none, gives each label key its own label word, and in a keyed
//      choice makes each label branch its label step, with no Loop and
//      no VendorPinned above it.  fixy/session/Fold.h states
//      the six rules, and ensure_choices_well_formed below names the
//      rule that a choice breaks;
//   6. the delegated protocol of each Delegate and each Accept is
//      well-formed outside every Loop.  The endpoint travels to another
//      participant, so a Continue in the delegated protocol cannot name a
//      Loop of the carrier;
//   7. no combinator is one that no plain protocol holds: Stop, Commit,
//      Roll and Abort;
//   8. the protocol of each named state is well-formed outside every Loop,
//      so a Continue in it binds a Loop in it.  No named state reaches
//      itself: each entry check refuses a cycle of names with
//      Protocol_Named_State_Cycle.
//
// A Send or a Recv of a PeerMsg or a Labelled is keyed.  Outside a choice
// it is the Select or the Offer of that one branch, and the handle puts
// its label word on the wire (fixy/session/Transport.h).
//
// LoopCtx is void outside a loop.  A Loop type as LoopCtx, the form the
// handle carries, means inside one loop after its first step.

namespace detail {

// The walk starts outside every loop when the loop context names no Loop,
// and inside one loop after its first step when it names one.
[[nodiscard]] consteval ::fixy::session::transition::well_formed_algebra::position
position_of(std::meta::info loop_ctx) {
    if (std::meta::dealias(inner_loop_ctx_of(loop_ctx)) == ^^void) return {false, true};
    return {true, true};
}

// A function at namespace scope that is not a template, so no
// translation unit can specialize the answer.
[[nodiscard]] consteval bool well_formed_of(std::meta::info protocol, std::meta::info loop_ctx) {
    require_registered_head(protocol);
    require_agreeing_members(protocol);
    // A Versioned at the root is read by the rules of the section on versions,
    // and the fold reads its protocol.  The fold refuses a Versioned at each
    // other place.
    namespace tr = ::fixy::session::transition;
    const bool is_versioned = tr::is_versioned_root(protocol_registry, protocol);
    if (is_versioned && tr::first_version_fault(protocol_registry, protocol).fault != tr::version_fault::none) {
        return false;
    }
    const std::meta::info body = is_versioned ? tr::decompose(protocol_registry, protocol).next : protocol;
    return tr::fold(protocol_registry, body, tr::well_formed_algebra{protocol_registry}, position_of(loop_ctx));
}

}  // namespace detail

template <typename P, typename LoopCtx = void>
using is_well_formed = std::bool_constant<detail::well_formed_of(^^P, ^^LoopCtx)>;

template <typename P>
concept is_well_formed_v = detail::well_formed_of(^^P, ^^void);

namespace detail {

// Appends each character of a piece to a text that a constant evaluation
// builds.  Complexity: linear in the piece.
template <class Text>
consteval void append_piece(Text& text, ::foundation::core::TextView piece) {
    for (char const character : piece)
        text += character;
}

// The text of a refusal of the protocol P: "fixy::session::diagnostic
// [CODE]: the WHAT NODE VERDICT: RULE.", with "(none)" for a null node.
// Complexity: linear in the length of the text.
template <typename P>
consteval std::string_view node_fault_message(::foundation::core::TextView code, ::foundation::core::TextView what,
                                              std::meta::info node, ::foundation::core::TextView verdict,
                                              ::foundation::core::TextView rule) {
    ::foundation::reflect::anchored_t<^^P, std::string> text = "fixy::session::diagnostic [";
    append_piece(text, code);
    append_piece(text, "]: the ");
    append_piece(text, what);
    append_piece(text, " ");
    if (node == std::meta::info{})
        append_piece(text, "(none)");
    else
        text += std::meta::display_string_of(node);
    append_piece(text, " ");
    append_piece(text, verdict);
    append_piece(text, ": ");
    append_piece(text, rule);
    append_piece(text, ".");
    return std::define_static_string(text);
}

}  // namespace detail

// Names the first choice of P that breaks a rule of the section on
// branches and labels of fixy/session/Fold.h, and the rule.
// Complexity: the sum of O(b²) over the choices of P.
template <typename P>
consteval void ensure_choices_well_formed() noexcept {
    detail::require_registered_head(^^P);
    constexpr ::fixy::session::transition::choice_verdict verdict =
        ::fixy::session::transition::first_faulty_choice(detail::protocol_registry, ^^P);
    static_assert(verdict.fault == ::fixy::session::transition::choice_fault::none,
                  detail::node_fault_message<P>("Protocol_Choice_Ill_Formed", "choice", verdict.choice,
                                                "is not well-formed",
                                                ::fixy::session::transition::choice_fault_name(verdict.fault)));
}

// Names the first node of P that breaks a rule of recursion of the section
// on recursion of fixy/session/Fold.h, and the rule: a Var with no Rec of its
// name above it, a Var with no step or choice since its Rec, a Rec inside a
// Rec of the same name, or a loop over a terminal.  A mint refuses each such
// protocol through is_well_formed_v.  Complexity: linear in the size of P.
template <typename P>
consteval void ensure_recursion_well_formed() noexcept {
    detail::require_registered_head(^^P);
    constexpr ::fixy::session::transition::recursion_verdict verdict =
        ::fixy::session::transition::first_recursion_fault(detail::protocol_registry, ^^P);
    static_assert(verdict.fault == ::fixy::session::transition::recursion_fault::none,
                  detail::node_fault_message<P>(::fixy::session::transition::recursion_fault_code(verdict.fault),
                                                "node", verdict.node_type, "breaks a rule of recursion",
                                                ::fixy::session::transition::recursion_fault_text(verdict.fault)));
}

// Names the first node of P that breaks a rule of the section on versions of
// fixy/session/Fold.h, and the rule: a Versioned below the root, versions
// out of order, a positional choice or a label with no wire number under a
// Versioned, a label span that is not valid, a choice with no label in a
// version, or a keyed step that a version drops.  A mint refuses each such
// protocol through is_well_formed_v.  Complexity: linear in the size of P,
// times the count of the versions at each choice.
template <typename P>
consteval void ensure_versions_well_formed() noexcept {
    detail::require_registered_head(^^P);
    constexpr ::fixy::session::transition::version_verdict verdict =
        ::fixy::session::transition::first_version_fault(detail::protocol_registry, ^^P);
    static_assert(verdict.fault == ::fixy::session::transition::version_fault::none,
                  detail::node_fault_message<P>(::fixy::session::transition::version_fault_code(verdict.fault), "node",
                                                verdict.node_type, "breaks a rule of versions",
                                                ::fixy::session::transition::version_fault_text(verdict.fault)));
}

// A query reads the families of the registry where it stands, and the
// first read of the family `core` counts it against its seals
// (fixy/session/Registry.h).  The check file of this header checks that
// each registration of the registry is coherent.

}  // namespace fixy::session
