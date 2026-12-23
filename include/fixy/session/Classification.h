#pragma once

// The walk that classifies a session payload.
//
// The walk reads each component of a payload.  It gives the facts of the
// payload and the gates that read them.  fixy/session/Flow.h gives what a
// message does to the permission sets of its two endpoints.
//
// ── How the header finds the tokens ─────────────────────────────────
//
// The walk reads every component of the payload, as
// foundation/reflect/TypeComponents.h defines a component.  A walk that
// read the marker only at the top of the payload would send
// std::pair<Transferable<int, X, B>, int> with an empty set, and the sender
// would keep X in its set while the recipient held the token.  The walk
// also knows how each component was reached:
//
//   owned      the root, a base, a by-value member of an owned class, and
//              the value that a marker carries
//   aliased    through a pointer, a reference, a reference member, or a
//              root that is itself a reference type
//   in union   a member of a union, which covers std::optional and
//              std::variant, whose storage is a union
//   in array   an element of an array
//   named      a template argument.  The value holds no object of it, so
//              the walk reads it for delegation only
//
// A token counts only when the walk reaches it owned.  A token reached
// aliased is a second name for a token that stays with the sender.  A
// token in a union can be absent at run time.  A token in an array is
// several tokens of one tag, which a set cannot hold.  The walk refuses
// each of these, and it refuses these shapes too:
//
//   * a read proof, a share or a pool outside its marker
//   * a session endpoint that the payload holds, points at or names, and
//     a hand-off that it does not hold by value (the section on
//     delegation below)
//   * a type-erasure family: std::function, std::move_only_function,
//     std::copyable_function, std::function_ref and std::any, because
//     the static type does not name what they hold
//   * a class whose state the walk cannot read, which is the shape of a
//     lambda with captures
//   * a pointer to void, a pointer or a reference to a function, and a
//     pointer to a member function, because the walk cannot read what
//     they reach.  A class that holds one is admitted only when it states
//     that it is data: with a payload rule of the role data in its header
//     (fixy/session/Registry.h), or, for a class outside the base, with a
//     member type session_payload_is_data that the class itself declares.
//     The statement admits only these pointers below the class.  The walk
//     still reads each member, so a token, a proof, a share or an endpoint
//     in the class keeps its rule
//   * a class or a template that is only declared, behind a pointer, a
//     reference or a template argument
//   * one tag twice in one payload
//   * a fixy::Secret outside DeclassifyOnSend, and a type marked
//     constant_time_value outside CTPayload, as fixy/session/Classified.h
//     states.
//
// A refusal is a compile error.  Its text names the refused type.
//
// The walk reads each class behind a pointer or a reference for its
// members, and it instantiates a specialization for that read.  So a
// token in a member that no template argument names is seen too, and
// std::unique_ptr<Box<int>> cannot launder the token that Box holds.
// TypeComponents.h states the costs of that read.  A class that is only
// declared is complete in a different unit, so the verdict on it is a
// compile error of every trait here and never a value.
//
// One walk gives every answer of this header for a payload: the four
// sets, the refusal, the delegation and the hand-offs.  A sealed cache
// (the section of that name below) holds the result, so a translation
// unit walks each payload one time, and no user specialization changes
// a verdict.
//
// The walk enters each type one time for each reach.  A type that it
// reaches owned a second time is a second copy of the tokens it holds.
// The walk refuses that copy as one tag twice, and it does not read the
// type again.  So a struct of 1,024 members of one type reads that type
// one time, and a binary tree of by-value members reads each level one
// time.
//
// ── Delegation ──────────────────────────────────────────────────────
//
// A payload delegates when it gives the recipient authority over a
// session endpoint.  One form of delegation travels: the hand-off
// DelegatedSession<P, R, Pol, PS>, held by value.  Its endpoint keeps the
// tokens of PS in its own slots, so no set of the sender or of the receiver
// changes, and fixy/session/Delegate.h states the rules that it obeys.  In every
// session the walk refuses an endpoint that a type names outside that
// hand-off.  An endpoint that travels bare carries its permission set with
// no set change, and it skips the rules of the hand-off: the handle
// outside every Loop, with no brand, and no hand-off to a peer of its own
// session.  A hand-off that a template argument names holds no endpoint,
// and it changes no set.  The walk also refuses the carriers whose content
// it cannot read: a type-erasure family and a lambda with captures.
//
// A pointer to void and a pointer to a function name no endpoint type,
// but the walk cannot read what they reach, so every session refuses them
// (the list above).  Crash sessions and checkpoint sessions refuse the
// hand-off too, because their theories have no delegation.  Each of them
// reads payload_conveys_delegation_v, so the two sessions use one
// definition of delegation.
//
// The query reads every component of the payload, and every reach
// counts.  A pointer or a reference to an endpoint counts too.  The
// recipient can step the endpoint through it, and it is then a second
// name for the endpoint.  A template argument counts as well, because a
// type that names an endpoint can hold one.  A component delegates when
// it is one of these:
//
//   the hand-off       DelegatedSession<P, R, Pol, PS>
//   an endpoint        a class that declares a member type named protocol
//                      or protocol_type, and that is not a protocol
//                      itself.  Each handle, decorator and bridge of this
//                      tree has that shape: SessionHandle and its base,
//                      CrashWatched, CheckpointHandle, Recorded and
//                      SessionFromMachine.  The handle of a library that
//                      fixy does not know has it too
//
// The walk reads the members of each class it reaches.  A specialization
// that the payload points at or names is instantiated for the read, so a
// specialization that cannot be instantiated here stops the build with
// the diagnostic of its own template.
//
// The query also counts a component with content that it cannot read.
// Each of these can hold an endpoint that the static type does not name:
// a type-erasure family, a class with state that the walk cannot read (a
// lambda with captures), and a pointer to void.  A class or a template
// that is only declared stops the build.  The permission verdicts stop it
// with [Payload_Refused], and the delegation query with
// [Payload_Delegation_Unreadable].  A value would say different things in
// a unit that defines the class and in a unit that only declares it.
//
// A pointer or a reference to a function, and a pointer to a member
// function, delegate too.  The recipient runs the target, and the target
// can step an endpoint that the sender put in state the target reaches.
// The query cannot read the target, so it counts the pointer.
//
// What the query cannot see:
//
//   * an integer that holds the address of an endpoint, or an index
//     into a table of endpoints.  An integer has no type provenance, and
//     the query reads types.  std::uintptr_t is also the type of each
//     plain 64-bit count, so no type can name the address form
//   * a copy of the Resource of a live session.  A Resource of raw
//     pointers is a channel held as plain data, and no type marks it.
//
// The crash attack campaign pins each of these on its ledger.

#include <foundation/Platform.h>
#include <foundation/core/BuildText.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Text.h>
#include <foundation/permissions/PermSet.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/ReadView.h>
#include <foundation/permissions/SharedPermission.h>
#include <foundation/reflect/ConstevalList.h>
#include <foundation/reflect/ConstevalText.h>
#include <foundation/reflect/Hash.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeComponents.h>
#include <fixy/session/Classified.h>
#include <fixy/session/Fold.h>
#include <fixy/session/Protocol.h>
#include <fixy/session/Registry.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace fixy::session {

// ── The elements of a held permission set ───────────────────────────
//
// The set of a session handle or a hold names the token object that it
// keeps for each region, so each element carries the brand of its token:
//
//   Permission<Tag, Brand>   the token of the region Tag
//   LentOut<Tag, Brand>      the token, parked while a read loan is out
//   BorrowedIn<Tag, Brand>   a read loan of the region, from another set
//
// The region of each element is Tag.  A set holds one element for each
// region, so a step names a region by its tag.  A loan state is an empty
// class, so a PermSet holds it as it holds a token type.  A set of regions,
// such as the regions that a protocol delivers, holds bare tags.

template <class Tag, class Brand>
struct LentOut {};

template <class Tag, class Brand>
struct BorrowedIn {};

// The first component of a payload that gives authority over a session
// endpoint, as the head of this header states it.  None means that the
// payload delegates nothing.  A class that the query cannot read is a
// compile error and has no value here.
enum class DelegationCarrier : std::uint8_t {
    None,
    HandOff,
    Endpoint,
    TypeErasure,
    UnreadableState,
    OpaquePointer,
    FunctionPointer,
};

namespace detail {

// A walk of this header changes no vector in a loop.  Each list that a walk
// makes is a stack of fixy/session/Registry.h, and the walk reads it
// through a pointer.  That header states the costs of a vector in a
// constant evaluation of this GCC 16 build.
using ::fixy::session::transition::make_room;
using ::fixy::session::transition::push;
using ::fixy::session::transition::stack;
using ::fixy::session::transition::static_run;
using ::fixy::session::transition::to_static_run;

// ── Why a payload is refused ────────────────────────────────────────

enum class PayloadRefusal : std::uint8_t {
    None,
    TokenBehindPointer,
    TokenInUnion,
    TokenInArray,
    DuplicateTag,
    BareBorrowOrShare,
    TypeErasure,
    UnreadableState,
    IncompleteType,
    ClassifiedBare,
    ConstantTimeBare,
    BareEndpoint,
    HandOffNotOwned,
    OpaquePointer,
    FunctionPointer,
};

enum class PayloadReach : std::uint8_t {
    Owned,
    Aliased,
    InUnion,
    InArray,
    Named,
};

// The families the walk classifies by name.  Each entry reflects a class
// template, so one entry covers each specialization of it.

// A read proof, a read loan, a parked token, a share or a pool.  Each
// travels only inside a marker.
inline constexpr std::meta::info payload_proof_families[] = {
    ^^::foundation::permissions::ReadView,
    ^^::foundation::permissions::ReadLoan,
    ^^::foundation::permissions::LentPermission,
    ^^::foundation::permissions::SharedPermission,
    ^^::foundation::permissions::SharedPermissionGuard,
    ^^::foundation::permissions::SharedPermissionPool,
};

[[nodiscard]] consteval bool payload_is_specialization(std::meta::info type) noexcept {
    return std::meta::has_template_arguments(std::meta::dealias(type));
}

[[nodiscard]] consteval bool payload_family_is(std::meta::info type, std::meta::info family) noexcept {
    return payload_is_specialization(type) && std::meta::template_of(std::meta::dealias(type)) == family;
}

[[nodiscard]] consteval bool payload_family_is_on(std::meta::info type, static_run<std::meta::info> roster) noexcept {
    for (const std::meta::info family : roster) {
        if (payload_family_is(type, family)) return true;
    }
    return false;
}

// True for a specialization of a proof family.
[[nodiscard]] consteval bool payload_is_proof(std::meta::info type) noexcept {
    return payload_family_is_on(
        type, {payload_proof_families, sizeof(payload_proof_families) / sizeof(payload_proof_families[0])});
}

// True for a class of the standard library whose static type does not name what
// it holds: std::any, or a specialization of one of four function wrappers.
// The test compares the namespace and the name, so a session unit reads no
// header of these classes.  A unit whose payload holds one reads the header
// itself.  The test reads the class behind an alias, and the payload walk calls
// it for each member and each base that it reaches.
//
// The library declares each of the five directly in std.  A library that
// declares one in an inline namespace of std would hide it from this test, so
// test/fixy/test_session_ownership_attacks.cpp pins each of the five.
[[nodiscard]] consteval bool payload_erases_its_type(std::meta::info type) {
    const std::meta::info bare = std::meta::dealias(type);
    if (!std::meta::is_class_type(bare)) return false;
    const bool is_specialization = std::meta::has_template_arguments(bare);
    const std::meta::info named = is_specialization ? std::meta::template_of(bare) : bare;
    using ::foundation::reflect::has_identifier_named;
    const std::meta::info scope = std::meta::parent_of(named);
    if (!std::meta::is_namespace(scope) || !has_identifier_named(scope, "std")) return false;
    if (std::meta::parent_of(scope) != ^^::) return false;
    if (!is_specialization) return has_identifier_named(named, "any");
    return has_identifier_named(named, "function") || has_identifier_named(named, "move_only_function")
        || has_identifier_named(named, "copyable_function") || has_identifier_named(named, "function_ref");
}

// True when one of the `count` types at `types` is `type`.  Complexity:
// linear in `count`.
[[nodiscard]] consteval bool holds_type(const std::meta::info* types, std::size_t count,
                                        std::meta::info type) noexcept {
    for (std::size_t place = 0; place < count; ++place) {
        if (types[place] == type) return true;
    }
    return false;
}

[[nodiscard]] consteval bool holds_type(const stack<std::meta::info>& types, std::meta::info type) {
    return holds_type(types.items, types.top, type);
}

// ── The region of an element ────────────────────────────────────────

// True when the element is a token, a parked token or a read loan.
[[nodiscard]] consteval bool is_held_element(std::meta::info element) noexcept {
    const std::meta::info bare = std::meta::dealias(element);
    return payload_family_is(bare, ^^::foundation::permissions::Permission) || payload_family_is(bare, ^^LentOut)
        || payload_family_is(bare, ^^BorrowedIn);
}

// The region that a set element names: Tag for each element of a held set,
// and the element itself for a bare tag of a set of regions.
[[nodiscard]] consteval std::meta::info region_of(std::meta::info element) {
    const std::meta::info bare = std::meta::dealias(element);
    if (is_held_element(bare)) return std::meta::dealias(std::meta::template_arguments_of(bare)[0]);
    return bare;
}

// The loan state `state`, LentOut or BorrowedIn, of the region and the brand
// of the token `token`.
[[nodiscard]] consteval std::meta::info loan_state_of(std::meta::info state, std::meta::info token) {
    return std::meta::substitute(state, std::meta::template_arguments_of(std::meta::dealias(token)));
}

// ── The rule of a family ────────────────────────────────────────────
//
// A payload family of the session layer states its rule in the family of
// its own header (fixy/session/Registry.h, section Payload rules).  The
// walk reads the rule of each specialization that it reaches, and it
// names no family of an extension.  A specialization with no rule is read
// by its members.

using ::fixy::session::transition::payload_lookup;
using ::fixy::session::transition::payload_role;

// The rule of the family of one component, or a lookup that found none.  A
// specialization that the unit cannot complete has no rule here, and the
// walk refuses it as a class that it cannot read.  Complexity: one cached
// read of the registry for each shape.
[[nodiscard]] consteval payload_lookup payload_rule_of(std::meta::info type) {
    const std::meta::info bare = std::meta::dealias(type);
    const bool is_class = std::meta::is_class_type(bare) || std::meta::is_union_type(bare);
    if (!is_class || !std::meta::is_complete_type(bare)) return {};
    return ::fixy::session::transition::lookup_payload_rule(protocol_registry, bare);
}

// ── The spelling of a type with its brands erased ───────────────────
//
// A fresh brand is the closure type of a lambda at the site of a mint
// (foundation/Brand.h), and GCC prints a closure by its place in the unit.
// So the stable id of foundation/reflect/Hash.h refuses a type with a fresh
// brand, and no unit can store a hash of such a spelling for another unit.
// A hash that the program stores or that two units compare reads the type
// with its brands erased.  The walk writes DefaultBrand, the erased identity,
// at each brand position that the session layer knows: the brand argument of
// a payload rule, and argument 1 of Permission, LentOut, BorrowedIn, ReadLoan,
// LentPermission and the Ref of foundation/core/Ref.h.  A payload rule stands
// in the file of its shape (fixy/session/Registry.h), and a header of the
// foundation layer names no rule of this layer, so the walk names the Ref
// here, as it names the token.  It erases inside each template argument that
// is a type too, so a brand inside a marker, a Record, a Ref or a permission
// set goes.
//
// A type with no brand at these positions keeps its spelling, so its hash
// stays the same.  A brand at a position that the walk does not know stays,
// and the stable id refuses it.

// The brand position of a specialization that the session layer knows, or
// npos.
[[nodiscard]] consteval std::size_t known_brand_position(std::meta::info specialization) {
    const std::meta::info family = std::meta::template_of(specialization);
    if (family == ^^::foundation::permissions::Permission || family == ^^LentOut || family == ^^BorrowedIn
        || family == ^^::foundation::permissions::ReadLoan || family == ^^::foundation::permissions::LentPermission
        || family == ^^::foundation::core::Ref) {
        return 1;
    }
    const payload_lookup rule = payload_rule_of(specialization);
    return rule.is_found ? rule.entry.brand_argument : ::fixy::session::transition::npos;
}

// The type with DefaultBrand at each brand position that the walk knows.
// The answer is the reflection that the caller gave when the walk erases
// nothing.  Complexity: linear in the template arguments of the tree of the
// type, with one read of a payload rule for each specialization.
[[nodiscard]] consteval std::meta::info brand_erased(std::meta::info type) {
    const std::meta::info bare = std::meta::dealias(type);
    if (!std::meta::is_type(bare) || !std::meta::has_template_arguments(bare)) return type;
    const std::size_t brand_place = known_brand_position(bare);
    const ::fixy::session::transition::static_run<std::meta::info> arguments =
        ::fixy::session::transition::template_arguments_run(bare);
    stack<std::meta::info> written{};
    bool is_erased = false;
    for (std::size_t place = 0; place < arguments.length; ++place) {
        const std::meta::info argument = arguments[place];
        std::meta::info erased = argument;
        if (place == brand_place) {
            erased = ^^::foundation::brand::DefaultBrand;
        } else if (std::meta::is_type(argument)) {
            erased = brand_erased(argument);
        }
        is_erased = is_erased || erased != argument;
        push(written, erased);
    }
    return is_erased ? std::meta::substitute(std::meta::template_of(bare), written) : type;
}

// The stable id of the type with its brands erased.
[[nodiscard]] consteval std::uint64_t brand_erased_type_id(std::meta::info type) {
    return ::foundation::reflect::stable_type_id(brand_erased(type));
}

// True when a complete class states that it is data with a public member
// type of the name session_payload_is_data, which the class itself
// declares.  A class outside the base cannot open a family of the registry,
// so it states the role data this way, with a comment beside the member
// that gives the reason.  A forward declaration has no member, so no unit
// can state it for a class that it only declares, and the read takes only
// a member of the class itself, so a derived class does not inherit the
// statement.  Complexity: linear in the members of the class.
[[nodiscard]] consteval bool states_data_by_member(std::meta::info type) {
    for (const std::meta::info member : std::meta::members_of(type, std::meta::access_context::unprivileged())) {
        if (std::meta::is_type_alias(member) && std::meta::has_identifier(member)
            && std::meta::identifier_of(member) == "session_payload_is_data") {
            return true;
        }
    }
    return false;
}

// True when a class states that it is data: its payload rule has the role
// data, or the class states it by its member.  Below such a class the walk
// admits a pointer to void and a pointer to a function, and it reads each
// other component as it reads each class.
[[nodiscard]] consteval bool is_stated_data(std::meta::info type, const payload_lookup& rule) {
    if (rule.is_found) return rule.entry.role == payload_role::data;
    const std::meta::info bare = std::meta::dealias(type);
    const bool is_class = std::meta::is_class_type(bare) || std::meta::is_union_type(bare);
    return is_class && std::meta::is_complete_type(bare) && states_data_by_member(bare);
}

// The rule of a keyed message, or a lookup that found none.
[[nodiscard]] consteval payload_lookup message_rule_of(std::meta::info type) {
    const payload_lookup rule = payload_rule_of(type);
    if (!rule.is_found || rule.entry.role != payload_role::message) return {};
    return rule;
}

// Has no constant definition.  A call to it stops the constant evaluation,
// and the diagnostic names it.
void a_payload_rule_names_an_argument_that_the_payload_lacks() noexcept;

// The template argument at `place` of the `count` arguments at `argument`,
// which a rule names.  A place past the arguments stops the build.
[[nodiscard]] consteval std::meta::info rule_argument(const std::meta::info* argument, std::size_t count,
                                                      std::size_t place) {
    if (place >= count) a_payload_rule_names_an_argument_that_the_payload_lacks();
    return argument[place];
}

// The template argument at `place` of a specialization, which a rule names.
[[nodiscard]] consteval std::meta::info rule_argument_of(std::meta::info type, std::size_t place) {
    const ::fixy::session::transition::static_run<std::meta::info> arguments =
        ::fixy::session::transition::template_arguments_run(std::meta::dealias(type));
    return std::meta::dealias(rule_argument(arguments.data, arguments.size(), place));
}

// The protocol of the endpoint of a hand-off, the value that its rule
// names.
[[nodiscard]] consteval std::meta::info hand_off_protocol_of(std::meta::info hand_off) {
    return rule_argument_of(hand_off, payload_rule_of(hand_off).entry.value_argument);
}

// ── What delegates ──────────────────────────────────────────────────

// True when the type is a session protocol: its head is a combinator
// that fixy/session/Protocol.h, or a header that extends it, registers.
[[nodiscard]] consteval bool is_session_protocol_type(std::meta::info type) {
    return std::meta::is_type(type) && ::fixy::session::transition::is_registered(protocol_registry, type);
}

// True when the class declares a member type named protocol or
// protocol_type, which is how an endpoint names the protocol it runs.
// Complexity: linear in the number of members.
[[nodiscard]] consteval bool has_protocol_member(std::meta::info type) {
    for (const std::meta::info member : std::meta::members_of(type, std::meta::access_context::unchecked())) {
        if (!std::meta::is_type(member) || !std::meta::has_identifier(member)) continue;
        if (::foundation::reflect::is_named(member, "protocol")) return true;
        if (::foundation::reflect::is_named(member, "protocol_type")) return true;
    }
    return false;
}

// What one component of a payload carries.  The carrier of a class that the
// walk cannot read is None, and is_readable is false.  The walk instantiates
// each specialization it reaches, so such a class has no definition here.
struct carrier_reading {
    DelegationCarrier carrier = DelegationCarrier::None;
    bool is_readable = true;
};

[[nodiscard]] consteval carrier_reading delegation_carrier_of(::foundation::reflect::TypeNode node,
                                                              const payload_lookup& rule) {
    const std::meta::info type = node.type;
    if (type == std::meta::info{}) return {};
    if (rule.is_found && rule.entry.role == payload_role::hand_off) return {DelegationCarrier::HandOff};
    if (payload_erases_its_type(type)) return {DelegationCarrier::TypeErasure};
    if (std::meta::is_pointer_type(type)
        && std::meta::is_void_type(std::meta::remove_cv(std::meta::remove_pointer(type)))) {
        return {DelegationCarrier::OpaquePointer};
    }
    // The walk reaches the function type through a pointer or a reference
    // to it.  A pointer to a member function has no component below it,
    // so the query reads it here.
    if (std::meta::is_function_type(type) || std::meta::is_member_function_pointer_type(type)) {
        return {DelegationCarrier::FunctionPointer};
    }
    if (!std::meta::is_class_type(type) && !std::meta::is_union_type(type)) return {};
    if (!node.may_read_members) return {.carrier = DelegationCarrier::None, .is_readable = false};
    if (::foundation::reflect::holds_unreadable_state(node)) return {DelegationCarrier::UnreadableState};
    // A protocol is a type that names a conversation.  It is not an
    // endpoint of one, although VendorPinned declares a member protocol.
    if (has_protocol_member(type) && !is_session_protocol_type(type)) return {DelegationCarrier::Endpoint};
    return {};
}

// ── The walk ────────────────────────────────────────────────────────

// The families that the walk reads by their rule or by name.  The walk
// does not read the members of such a family.  None of them is an
// endpoint.  The walk names only the families that a layer below the
// session layer defines: the token, the classified value and the proofs.
// Each other family comes from the role of its payload rule.
enum class PayloadFamily : std::uint8_t {
    Other,
    Token,  // Permission<Tag, Brand>
    Moves,  // the role moves: Transferable<T, Tag, Brand>, Returned<T, Tag, Brand>
    Lends,  // the role lends: Borrowed<T, Tag, Brand>
    Releases,  // the role releases: Released<T, Tag, Brand>
    Share,  // the role share: SharedReader<Tag, Brand>
    Keyed,  // the role message: PeerMsg<Q, L, U>, Labelled<L, U>
    Declassified,  // the role declassified: DeclassifyOnSend<T, Policy>
    ConstantTime,  // the role constant_time: CTPayload<T>
    Classified,  // fixy::Secret<T>
    Proof,  // a family of payload_proof_families
};

[[nodiscard]] consteval PayloadFamily payload_family_of(std::meta::info type, const payload_lookup& rule) {
    if (!payload_is_specialization(type)) return PayloadFamily::Other;
    const std::meta::info family = std::meta::template_of(std::meta::dealias(type));
    if (family == ^^::foundation::permissions::Permission) return PayloadFamily::Token;
    if (family == ^^::fixy::Secret) return PayloadFamily::Classified;
    if (payload_is_proof(type)) return PayloadFamily::Proof;
    if (!rule.is_found) return PayloadFamily::Other;
    switch (rule.entry.role) {
        case payload_role::moves:
            return PayloadFamily::Moves;
        case payload_role::lends:
            return PayloadFamily::Lends;
        case payload_role::releases:
            return PayloadFamily::Releases;
        case payload_role::share:
            return PayloadFamily::Share;
        case payload_role::message:
            return PayloadFamily::Keyed;
        case payload_role::declassified:
            return PayloadFamily::Declassified;
        case payload_role::constant_time:
            return PayloadFamily::ConstantTime;
        // A hand-off is a carrier of delegation, which the walk reads where
        // it reads every other carrier.  Plain data has no family of its own.
        case payload_role::members:
        case payload_role::hand_off:
        case payload_role::data:
            return PayloadFamily::Other;
        default:
            break;
    }
    return PayloadFamily::Other;
}

// One component: its type, a flag that says if the walk can read its
// members, how the walk reached it, and a flag set on the value that a
// CTPayload carries and on its parts, the one place where a constant-time
// value can travel.  The last flag is set on each component below a class
// that states that it is data, where a pointer that the walk cannot read
// is admitted.
struct PayloadNode {
    std::meta::info type{};
    bool readable = false;
    PayloadReach reach = PayloadReach::Owned;
    bool in_ct_carrier = false;
    bool in_stated_data = false;
};

[[nodiscard]] consteval bool is_same_payload_node(const PayloadNode& lhs, const PayloadNode& rhs) noexcept {
    return lhs.type == rhs.type && lhs.readable == rhs.readable && lhs.reach == rhs.reach
        && lhs.in_ct_carrier == rhs.in_ct_carrier && lhs.in_stated_data == rhs.in_stated_data;
}

// What the walk found in one payload.  This form holds stacks, so it
// lives only inside a constant evaluation.  payload_facts below keeps the
// results in a form that a static data member can hold.
struct PayloadCensus {
    // The token types, Permission<Tag, Brand>, that the payload moves, lends
    // and releases.
    stack<std::meta::info> moved;
    stack<std::meta::info> lent;
    stack<std::meta::info> released;
    // Each DelegatedSession that the payload holds by value, and the elements
    // of the sets that the endpoints of those hand-offs hold.
    stack<std::meta::info> hand_offs;
    stack<std::meta::info> handed;
    bool carries_share = false;
    PayloadRefusal refusal = PayloadRefusal::None;
    std::meta::info refused_type{};
    // The first component that delegates or that the walk cannot read.
    bool has_carrier = false;
    DelegationCarrier carrier = DelegationCarrier::None;
    bool is_carrier_readable = true;
    std::meta::info carrier_type{};
};

// A node that the walk entered, and the first token that it found owned
// below that node, or null.
struct PayloadVisit {
    PayloadNode node{};
    std::meta::info first_token{};
};

// `parts` holds one run of parts for each class that the walk is inside.
// The run of a class is above the run of the class that holds it, and the
// walk takes the run off when it leaves the class.  `stated_depth` counts
// the classes that state that they are data and that the walk is inside.
struct PayloadWalk {
    PayloadCensus census;
    stack<PayloadVisit> visits;
    stack<PayloadNode> parts;
    std::size_t stated_depth = 0;
};

// The walk stops when it has a refusal and knows the first carrier.
[[nodiscard]] consteval bool is_walk_settled(const PayloadWalk& walk) noexcept {
    return walk.census.refusal != PayloadRefusal::None && walk.census.has_carrier;
}

consteval void refuse_payload(PayloadWalk& walk, PayloadRefusal why, std::meta::info type) noexcept {
    if (walk.census.refusal != PayloadRefusal::None) return;
    walk.census.refusal = why;
    walk.census.refused_type = type;
}

consteval void note_carrier(PayloadWalk& walk, carrier_reading reading, std::meta::info type) noexcept {
    if (walk.census.has_carrier) return;
    if (reading.is_readable && reading.carrier == DelegationCarrier::None) return;
    walk.census.has_carrier = true;
    walk.census.is_carrier_readable = reading.is_readable;
    walk.census.carrier = reading.carrier;
    walk.census.carrier_type = type;
}

// Records one element that the payload moves, lends, releases or hands
// over, and refuses an element whose region the payload names already.  Two
// brands of one tag are one region here, because a set holds one element for
// each tag.  A refused payload changes no set, so the walk records nothing
// after a refusal.  Complexity: linear in the elements that the walk recorded.
consteval void record_payload_element(PayloadWalk& walk, stack<std::meta::info> PayloadCensus::* into,
                                      std::meta::info element, std::meta::info at) {
    if (walk.census.refusal != PayloadRefusal::None) return;
    const std::meta::info bare = std::meta::dealias(element);
    const std::meta::info region = region_of(bare);
    for (const auto held :
         {&PayloadCensus::moved, &PayloadCensus::lent, &PayloadCensus::released, &PayloadCensus::handed}) {
        const stack<std::meta::info>& recorded = walk.census.*held;
        for (std::size_t place = 0; place < recorded.top; ++place) {
            if (region_of(recorded.items[place]) != region) continue;
            refuse_payload(walk, PayloadRefusal::DuplicateTag, at);
            return;
        }
    }
    push(walk.census.*into, bare);
}

[[nodiscard]] consteval PayloadRefusal payload_refusal_for_reach(PayloadReach reach) noexcept {
    switch (reach) {
        case PayloadReach::Aliased:
            return PayloadRefusal::TokenBehindPointer;
        case PayloadReach::InUnion:
            return PayloadRefusal::TokenInUnion;
        case PayloadReach::InArray:
            return PayloadRefusal::TokenInArray;
        case PayloadReach::Owned:
        case PayloadReach::Named:
            return PayloadRefusal::None;
        default:
            break;
    }
    return PayloadRefusal::None;
}

[[nodiscard]] consteval PayloadRefusal payload_refusal_for_carrier(DelegationCarrier carrier) noexcept {
    switch (carrier) {
        case DelegationCarrier::Endpoint:
            return PayloadRefusal::BareEndpoint;
        case DelegationCarrier::TypeErasure:
            return PayloadRefusal::TypeErasure;
        case DelegationCarrier::UnreadableState:
            return PayloadRefusal::UnreadableState;
        // The walk cannot read what an opaque pointer or a function pointer
        // reaches, and it can reach a token or an endpoint, so the walk
        // fails closed.  A class that holds one can state that it is data,
        // and the walk then admits such a pointer below that class.
        case DelegationCarrier::OpaquePointer:
            return PayloadRefusal::OpaquePointer;
        case DelegationCarrier::FunctionPointer:
            return PayloadRefusal::FunctionPointer;
        case DelegationCarrier::None:
        case DelegationCarrier::HandOff:
            return PayloadRefusal::None;
        default:
            break;
    }
    return PayloadRefusal::None;
}

// A marker or a token counts only when the walk reaches it owned.
[[nodiscard]] consteval bool is_owned_or_refused(PayloadWalk& walk, const PayloadNode& node) noexcept {
    if (node.reach == PayloadReach::Owned) return true;
    refuse_payload(walk, payload_refusal_for_reach(node.reach), node.type);
    return false;
}

consteval std::meta::info visit_payload_node(PayloadWalk& walk, PayloadNode node);

// A hand-off records the elements of the set of its endpoint, and it moves
// none of them: the endpoint keeps their tokens in its own slots, so the
// set of the sender and the set of the receiver do not change.  The gates
// of fixy/session/Flow.h refuse a hand-off whose elements name a region of
// the set of the sender or of the receiver.  A hand-off that a template
// argument names holds no endpoint.  A hand-off behind a pointer, in a
// union or in an array is refused: it travels by value, one time, so that
// one recipient holds the endpoint and its tokens.  The first token of a
// hand-off is the hand-off, when its set holds an element.  `argument`
// points to the `count` template arguments of the hand-off, and the rule
// names the argument of the set.
[[nodiscard]] consteval std::meta::info take_hand_off(PayloadWalk& walk, const PayloadNode& node,
                                                      const std::meta::info* argument, std::size_t count,
                                                      const payload_lookup& rule) {
    if (node.reach == PayloadReach::Named) return {};
    if (node.reach != PayloadReach::Owned) {
        refuse_payload(walk, PayloadRefusal::HandOffNotOwned, node.type);
        return {};
    }
    const std::meta::info inner_set = std::meta::dealias(rule_argument(argument, count, rule.entry.set_argument));
    const ::foundation::reflect::ConstevalList<std::meta::info> inner_elements =
        ::foundation::reflect::read_template_arguments(inner_set);
    for (const std::meta::info element : inner_elements)
        record_payload_element(walk, &PayloadCensus::handed, element, node.type);
    if (walk.census.refusal == PayloadRefusal::None) push(walk.census.hand_offs, node.type);
    return inner_elements.is_empty() ? std::meta::info{} : node.type;
}

// A marker records its token, Permission<Tag, Brand>, and the value that it
// carries is a by-value member of the marker.  `argument` points to the
// `count` template arguments of the marker, and the rule names the tag, the
// brand and the value.  A rule that names no brand stops the build.
[[nodiscard]] consteval std::meta::info take_marker(PayloadWalk& walk, const PayloadNode& node,
                                                    const std::meta::info* argument, std::size_t count,
                                                    const payload_lookup& rule,
                                                    stack<std::meta::info> PayloadCensus::* into) {
    if (!is_owned_or_refused(walk, node)) return {};
    record_payload_element(walk, into,
                           std::meta::substitute(^^::foundation::permissions::Permission,
                                                 {rule_argument(argument, count, rule.entry.tag_argument),
                                                  rule_argument(argument, count, rule.entry.brand_argument)}),
                           node.type);
    static_cast<void>(visit_payload_node(
        walk, PayloadNode{::foundation::reflect::bare_type(rule_argument(argument, count, rule.entry.value_argument)),
                          true, PayloadReach::Owned}));
    return node.type;
}

// Puts the nodes one step below a class on `parts`: each base and each
// non-static data member, in declaration order.  Returns their count.
[[nodiscard]] consteval std::size_t push_payload_parts(stack<PayloadNode>& parts, const PayloadNode& node) {
    namespace refl = ::foundation::reflect;
    const bool is_union = std::meta::is_union_type(node.type);
    const PayloadReach part_reach = is_union && node.reach == PayloadReach::Owned ? PayloadReach::InUnion : node.reach;
    const PayloadReach alias_reach = node.reach == PayloadReach::Named ? PayloadReach::Named : PayloadReach::Aliased;
    const auto unchecked = std::meta::access_context::unchecked();
    const std::size_t first = parts.top;
    const refl::ConstevalList<std::meta::info> bases = refl::read_bases(node.type, unchecked);
    make_room(parts, bases.size());
    for (const std::meta::info base : bases) {
        parts.items[parts.top++] =
            PayloadNode{refl::bare_type(std::meta::type_of(base)), true, part_reach, node.in_ct_carrier};
    }
    const refl::ConstevalList<std::meta::info> members = refl::read_nonstatic_data_members(node.type, unchecked);
    make_room(parts, members.size());
    for (const std::meta::info member : members) {
        const std::meta::info member_type = std::meta::type_of(member);
        if (std::meta::is_reference_type(member_type)) {
            const refl::TypeNode reached =
                refl::node_reached_indirectly(member_type, refl::SpecializationRead::Instantiating);
            parts.items[parts.top++] = PayloadNode{reached.type, reached.may_read_members, alias_reach};
        } else {
            parts.items[parts.top++] = PayloadNode{refl::bare_type(member_type), true, part_reach, node.in_ct_carrier};
        }
    }
    return parts.top - first;
}

// The place of the argument that names the value a family carries.  is_carried
// is false for a family that carries no value.  A rule that names no value has
// the place npos, and the read of that argument stops the build, so the two
// cases stay apart.
struct carried_argument {
    bool is_carried = false;
    std::size_t place = ::fixy::session::transition::npos;
};

// The rule of a family names its value, and a classified value is the
// first argument of its Secret.  A token, a share and a proof carry no
// value that can hold an endpoint.
[[nodiscard]] consteval carried_argument carried_value_argument(PayloadFamily family,
                                                                const payload_lookup& rule) noexcept {
    switch (family) {
        case PayloadFamily::Moves:
        case PayloadFamily::Lends:
        case PayloadFamily::Releases:
        case PayloadFamily::Declassified:
        case PayloadFamily::ConstantTime:
        case PayloadFamily::Keyed:
            return {.is_carried = true, .place = rule.entry.value_argument};
        case PayloadFamily::Classified:
            return {.is_carried = true, .place = 0};
        case PayloadFamily::Other:
        case PayloadFamily::Token:
        case PayloadFamily::Share:
        case PayloadFamily::Proof:
            return {};
        default:
            break;
    }
    return {};
}

// Reads one template argument as a type that the value names, for
// delegation only.  The value holds no object of it.
consteval void visit_named_argument(PayloadWalk& walk, std::meta::info argument) {
    namespace refl = ::foundation::reflect;
    std::meta::info argument_type{};
    if (std::meta::is_type(argument)) {
        argument_type = argument;
    } else if (std::meta::is_value(argument) || std::meta::is_object(argument)) {
        argument_type = std::meta::type_of(argument);
    } else {
        return;
    }
    const refl::TypeNode reached =
        refl::node_reached_indirectly(argument_type, refl::SpecializationRead::Instantiating);
    static_cast<void>(
        visit_payload_node(walk, PayloadNode{reached.type, reached.may_read_members, PayloadReach::Named}));
}

// Reads one node: its delegation, its template arguments, its family,
// and the nodes below it.  The walk reads the arguments and the parts
// from the last to the first, which is the order of the component walk of
// foundation/reflect/TypeComponents.h.  It returns the first token that
// the node holds owned, or null.
[[nodiscard]] consteval std::meta::info enter_payload_node(PayloadWalk& walk, const PayloadNode& node,
                                                           const payload_lookup& rule) {
    namespace refl = ::foundation::reflect;
    constexpr refl::SpecializationRead instantiating = refl::SpecializationRead::Instantiating;
    const std::meta::info type = node.type;
    const PayloadReach reach = node.reach;
    const PayloadFamily family = payload_family_of(type, rule);
    const refl::ConstevalList<std::meta::info> arguments =
        ::fixy::session::transition::detail::arguments_or_none(std::meta::dealias(type));
    const std::meta::info* const argument = arguments.begin();
    const std::size_t argument_count = arguments.size();

    if (family != PayloadFamily::Other) {
        // A family that the walk reads by its rule or by name is no
        // endpoint.  A named one is read for the value that it carries, and
        // for nothing else.
        const carried_argument carried = carried_value_argument(family, rule);
        if (reach == PayloadReach::Named) {
            if (carried.is_carried) visit_named_argument(walk, rule_argument(argument, argument_count, carried.place));
            return {};
        }
    } else {
        // Each other component says what it delegates, at every reach.
        const carrier_reading reading = delegation_carrier_of(refl::TypeNode{type, node.readable}, rule);
        // The carrier of a class that the walk cannot read is refused below,
        // so None stands for it only in the test of a vouched pointer.
        const DelegationCarrier kind = reading.carrier;
        // A class that states that it is data vouches only for the pointers
        // below it whose target the walk cannot read.  Each token, proof and
        // endpoint below it still counts.
        const bool is_vouched_pointer =
            node.in_stated_data
            && (kind == DelegationCarrier::OpaquePointer || kind == DelegationCarrier::FunctionPointer);
        if (is_vouched_pointer) return {};
        note_carrier(walk, reading, type);
        if (!reading.is_readable) {
            refuse_payload(walk, PayloadRefusal::IncompleteType, type);
            return {};
        }
        if (kind == DelegationCarrier::HandOff) return take_hand_off(walk, node, argument, argument_count, rule);
        if (kind != DelegationCarrier::None) {
            const PayloadRefusal refusal = payload_refusal_for_carrier(kind);
            if (refusal != PayloadRefusal::None) refuse_payload(walk, refusal, type);
            return {};
        }
        for (std::size_t index = argument_count; index-- > 0;) {
            visit_named_argument(walk, argument[index]);
            if (is_walk_settled(walk)) return {};
        }
    }

    switch (family) {
        case PayloadFamily::Token:
            if (!is_owned_or_refused(walk, node)) return {};
            record_payload_element(walk, &PayloadCensus::moved, type, type);
            return type;
        case PayloadFamily::Moves:
            return take_marker(walk, node, argument, argument_count, rule, &PayloadCensus::moved);
        case PayloadFamily::Lends:
            return take_marker(walk, node, argument, argument_count, rule, &PayloadCensus::lent);
        case PayloadFamily::Releases:
            return take_marker(walk, node, argument, argument_count, rule, &PayloadCensus::released);
        case PayloadFamily::Share:
            if (is_owned_or_refused(walk, node)) walk.census.carries_share = true;
            return {};
        // A keyed message is its label word and then the value of its
        // payload, which the value step of the handle moves.  The payload
        // counts as a member of the message.  A payload of void is no
        // class, so it adds nothing.
        case PayloadFamily::Keyed:
            return visit_payload_node(
                walk, PayloadNode{refl::bare_type(rule_argument(argument, argument_count, rule.entry.value_argument)),
                                  true, reach, node.in_ct_carrier});
        // The carrier declassifies at the transport, so the Secret it holds
        // is not read.  The value it will hand over is, for the tokens in
        // it.
        case PayloadFamily::Declassified:
            return visit_payload_node(
                walk, PayloadNode{refl::bare_type(rule_argument(argument, argument_count, rule.entry.value_argument)),
                                  true, reach});
        case PayloadFamily::ConstantTime:
            return visit_payload_node(
                walk, PayloadNode{refl::bare_type(rule_argument(argument, argument_count, rule.entry.value_argument)),
                                  true, reach, true});
        // The walk still reads the classified value for delegation, so the
        // carrier of the payload stays exact.
        case PayloadFamily::Classified:
            refuse_payload(walk, PayloadRefusal::ClassifiedBare, type);
            visit_named_argument(walk, argument[0]);
            return {};
        case PayloadFamily::Proof:
            refuse_payload(walk, PayloadRefusal::BareBorrowOrShare, type);
            return {};
        case PayloadFamily::Other:
            break;
        default:
            break;
    }
    if (reach != PayloadReach::Named && !node.in_ct_carrier && carries_constant_time_mark(type)) {
        refuse_payload(walk, PayloadRefusal::ConstantTimeBare, type);
        return {};
    }

    // A pointer to a data member names its class and its member type.  The
    // value holds an offset and no object of either, so the walk reads each
    // for delegation only.  A pointer to a member function is a carrier,
    // and the walk stopped on it above.
    if (std::meta::is_member_pointer_type(type)) {
        visit_named_argument(walk, refl::member_pointer_member_of(type));
        visit_named_argument(walk, refl::member_pointer_class_of(type));
        return {};
    }
    if (std::meta::is_pointer_type(type) || std::meta::is_reference_type(type)) {
        const std::meta::info element =
            std::meta::is_pointer_type(type) ? std::meta::remove_pointer(type) : std::meta::remove_reference(type);
        const refl::TypeNode reached = refl::node_reached_indirectly(element, instantiating);
        const PayloadReach element_reach = reach == PayloadReach::Named ? PayloadReach::Named : PayloadReach::Aliased;
        static_cast<void>(visit_payload_node(walk, PayloadNode{reached.type, reached.may_read_members, element_reach}));
        return {};
    }
    if (std::meta::is_array_type(type)) {
        const PayloadReach element_reach = reach == PayloadReach::Owned ? PayloadReach::InArray : reach;
        static_cast<void>(visit_payload_node(walk, PayloadNode{refl::bare_type(std::meta::remove_all_extents(type)),
                                                               node.readable, element_reach, node.in_ct_carrier}));
        return {};
    }
    if (!std::meta::is_class_type(type) && !std::meta::is_union_type(type)) return {};

    // A visit can make the storage of the parts larger, so the walk reads
    // each part through the stack, and not through a pointer that it keeps.
    const std::size_t first = walk.parts.top;
    const std::size_t part_count = push_payload_parts(walk.parts, node);
    std::meta::info first_token{};
    for (std::size_t index = part_count; index-- > 0;) {
        const std::meta::info found = visit_payload_node(walk, walk.parts.items[first + index]);
        if (first_token == std::meta::info{}) first_token = found;
        if (is_walk_settled(walk)) break;
    }
    walk.parts.top = first;
    return first_token;
}

// Enters a node one time for each reach.  A node that the walk reached
// owned before is a second copy of what it holds: a second copy of a
// token is one tag twice, and a second copy of a node with no token adds
// nothing.  A type cannot hold itself by value, so an owned node is never
// entered while the walk is inside it.  A path through a pointer can come
// back to a node, and the walk does not enter it again.  Complexity: one
// entry for each distinct node, times the scan of the entered nodes.
consteval std::meta::info visit_payload_node(PayloadWalk& walk, PayloadNode node) {
    if (is_walk_settled(walk)) return {};
    if (node.reach == PayloadReach::Named) node.in_ct_carrier = false;
    node.in_stated_data = walk.stated_depth != 0;
    const PayloadVisit* const seen = walk.visits.items;
    const std::size_t seen_count = walk.visits.top;
    for (std::size_t place = 0; place < seen_count; ++place) {
        if (!is_same_payload_node(seen[place].node, node)) continue;
        if (node.reach == PayloadReach::Owned && seen[place].first_token != std::meta::info{}) {
            refuse_payload(walk, PayloadRefusal::DuplicateTag, seen[place].first_token);
        }
        return seen[place].first_token;
    }
    const std::size_t index = walk.visits.top;
    push(walk.visits, PayloadVisit{node, {}});
    const payload_lookup rule = payload_rule_of(node.type);
    const std::size_t opens_stated = is_stated_data(node.type, rule) ? 1 : 0;
    walk.stated_depth += opens_stated;
    const std::meta::info first_token = enter_payload_node(walk, node, rule);
    walk.stated_depth -= opens_stated;
    walk.visits.items[index].first_token = first_token;
    return first_token;
}

// ── The facts of one payload ────────────────────────────────────────

// Each result of the walk, in a form that a static data member can hold.
// The type is structural, so it is the value argument of the cell of the
// sealed cache below.  The four sets are reflections of
// PermSet specializations.  A refused payload changes no set and hands
// off nothing.
struct PayloadFacts {
    PayloadRefusal refusal = PayloadRefusal::None;
    std::meta::info refused_type{};
    DelegationCarrier carrier = DelegationCarrier::None;
    bool is_carrier_readable = true;
    std::meta::info carrier_type{};
    std::meta::info sender_requires{};
    std::meta::info sender_gains{};
    std::meta::info receiver_requires{};
    std::meta::info receiver_gains{};
    // The elements of the sets that the endpoints of the hand-offs hold, as a
    // PermSet.
    std::meta::info hand_off_tags{};
    bool carries_share = false;
    // Each DelegatedSession that the payload holds by value, in a static
    // array.
    const std::meta::info* hand_off_data = nullptr;
    std::size_t hand_off_count = 0;

    [[nodiscard]] consteval static_run<std::meta::info> hand_offs() const noexcept {
        return {hand_off_data, hand_off_count};
    }
};

// The PermSet of the elements of a stack, in the order of the stack.
[[nodiscard]] consteval std::meta::info payload_perm_set_of(const stack<std::meta::info>& elements) {
    return std::meta::substitute(^^::foundation::permissions::PermSet, elements);
}

// The PermSet of the loan state `state` of each token of a stack.
[[nodiscard]] consteval std::meta::info payload_wrap_each(std::meta::info state, const stack<std::meta::info>& tokens) {
    stack<std::meta::info> wrapped{};
    for (std::size_t place = 0; place < tokens.top; ++place)
        push(wrapped, loan_state_of(state, tokens.items[place]));
    return payload_perm_set_of(wrapped);
}

// The walk of one payload, and its four sets.  The sender loses what it
// must hold, and the recipient loses what it must hold, so two sets name
// each side's loss too.  Each element keeps the brand of its token t, which
// is Permission<Tag, Brand>:
//
//   sender requires   moved, lent, and BorrowedIn<Tag, Brand> for each released t
//   sender gains      LentOut<Tag, Brand> for each lent t
//   receiver requires LentOut<Tag, Brand> for each released t
//   receiver gains    moved, BorrowedIn<Tag, Brand> for each lent t, and released
[[nodiscard]] consteval PayloadFacts payload_facts(std::meta::info payload) {
    namespace refl = ::foundation::reflect;
    PayloadWalk walk;
    // A payload typed as a reference names an object that stays with the
    // sender, so its tokens are reached aliased, as through a reference
    // member.
    if (std::meta::is_reference_type(std::meta::dealias(payload))) {
        const refl::TypeNode reached = refl::node_reached_indirectly(payload, refl::SpecializationRead::Instantiating);
        static_cast<void>(
            visit_payload_node(walk, PayloadNode{reached.type, reached.may_read_members, PayloadReach::Aliased}));
    } else {
        static_cast<void>(visit_payload_node(walk, PayloadNode{refl::bare_type(payload), true, PayloadReach::Owned}));
    }
    const PayloadCensus& census = walk.census;
    PayloadFacts facts{census.refusal, census.refused_type, census.carrier, census.is_carrier_readable,
                       census.carrier_type};
    if (census.refusal != PayloadRefusal::None) {
        const std::meta::info empty = std::meta::dealias(^^::foundation::permissions::EmptyPermSet);
        facts.sender_requires = facts.sender_gains = facts.receiver_requires = facts.receiver_gains = empty;
        facts.hand_off_tags = empty;
        return facts;
    }
    stack<std::meta::info> sender_requires{};
    stack<std::meta::info> receiver_gains{};
    for (std::size_t place = 0; place < census.moved.top; ++place) {
        push(sender_requires, census.moved.items[place]);
        push(receiver_gains, census.moved.items[place]);
    }
    for (std::size_t place = 0; place < census.lent.top; ++place) {
        const std::meta::info token = census.lent.items[place];
        push(sender_requires, token);
        push(receiver_gains, loan_state_of(^^BorrowedIn, token));
    }
    for (std::size_t place = 0; place < census.released.top; ++place) {
        const std::meta::info token = census.released.items[place];
        push(sender_requires, loan_state_of(^^BorrowedIn, token));
        push(receiver_gains, token);
    }
    facts.sender_requires = payload_perm_set_of(sender_requires);
    facts.sender_gains = payload_wrap_each(^^LentOut, census.lent);
    facts.receiver_requires = payload_wrap_each(^^LentOut, census.released);
    facts.receiver_gains = payload_perm_set_of(receiver_gains);
    facts.hand_off_tags = payload_perm_set_of(census.handed);
    facts.carries_share = census.carries_share;
    const static_run<std::meta::info> hand_offs = to_static_run(census.hand_offs);
    facts.hand_off_data = hand_offs.begin();
    facts.hand_off_count = hand_offs.size();
    return facts;
}

// ── The sealed cache ────────────────────────────────────────────────
//
// Every verdict of this header comes from payload_facts_of, and a user
// cannot change what it returns.  payload_facts is not a template, so no
// explicit specialization of it exists.  The cache is an alias template,
// which cannot be specialized either, and the reader takes the facts from
// the value argument of the cell that the alias names.  A specialization
// of the cell class changes its body, which no reader reads.  GCC keeps
// one specialization of an alias template for each argument, so a
// translation unit walks each payload type one time.

// The cell of the facts of one payload.  It holds nothing.
template <PayloadFacts Facts>
struct payload_facts_cell {};

template <class P>
using payload_facts_cached = payload_facts_cell<payload_facts(^^P)>;

// The facts of a payload.  Complexity: one walk for each payload type in
// a translation unit, and a lookup after that.
[[nodiscard]] consteval PayloadFacts payload_facts_of(std::meta::info payload) {
    const std::meta::info cell = std::meta::dealias(std::meta::substitute(^^payload_facts_cached, {payload}));
    return std::meta::extract<PayloadFacts>(std::meta::template_arguments_of(cell)[0]);
}

// The refusal and its type, for the text of a diagnostic.
struct PayloadVerdict {
    PayloadRefusal refusal = PayloadRefusal::None;
    std::meta::info refused_type{};
};

[[nodiscard]] consteval ::foundation::core::TextView payload_refusal_reason(PayloadRefusal why) noexcept {
    switch (why) {
        case PayloadRefusal::None:
            return "";
        case PayloadRefusal::TokenBehindPointer:
            return "it reaches a permission token through a pointer or a reference.  The token stays with the sender, "
                   "so the recipient would hold a second name for it.  Move the token by value";
        case PayloadRefusal::TokenInUnion:
            return "it holds a permission token in a union, a std::optional or a std::variant.  The token can be "
                   "absent at run time, and the set change cannot depend on a value";
        case PayloadRefusal::TokenInArray:
            return "it holds a permission token in an array.  That is several tokens of one tag, and a permission "
                   "set holds each tag once";
        case PayloadRefusal::DuplicateTag:
            return "it names one permission tag twice.  A permission set holds each tag once";
        case PayloadRefusal::BareBorrowOrShare:
            return "it holds a read proof, a share or a pool outside its marker.  A read proof travels only as "
                   "Borrowed<T, Tag, Brand>, and a share only as SharedReader<Tag, Brand>, so that a set records "
                   "the loan";
        case PayloadRefusal::TypeErasure:
            return "it holds a type-erasure family.  The static type does not name what it holds, so a token "
                   "inside it would move with no set change";
        case PayloadRefusal::UnreadableState:
            return "it holds a class whose state the walk cannot read, such as a lambda with captures";
        case PayloadRefusal::IncompleteType:
            return "it reaches a class or a template that is only declared, so nothing says what it holds";
        case PayloadRefusal::ClassifiedBare:
            return "it holds a fixy::Secret outside DeclassifyOnSend.  A classified value on a channel leaves "
                   "classification, and that needs a named policy.  Carry it as DeclassifyOnSend<T, Policy>";
        case PayloadRefusal::ConstantTimeBare:
            return "it holds a constant-time value outside CTPayload.  A bare value offers == and element access, "
                   "which can branch on the content.  Carry it as CTPayload<T>";
        case PayloadRefusal::BareEndpoint:
            return "it holds, points at or names a session endpoint outside DelegatedSession.  A bare endpoint "
                   "moves its permission set with no set change, and the rules of fixy/session/Delegate.h do not "
                   "run.  Hand the endpoint over with mint_delegated_session";
        case PayloadRefusal::HandOffNotOwned:
            return "it reaches a DelegatedSession through a pointer, a reference, a union or an array.  A hand-off "
                   "travels by value, one time, so that one recipient holds the endpoint and its tokens";
        case PayloadRefusal::OpaquePointer:
            return "it holds a pointer to void.  The walk cannot read what it points at, which can be a token or a "
                   "session endpoint.  Send a typed value.  If the pointer names bytes that hold no token and no "
                   "endpoint, state the class that holds it as data with a member type session_payload_is_data.  "
                   "The statement admits only such pointers: each token, proof and endpoint of the class still "
                   "counts";
        case PayloadRefusal::FunctionPointer:
            return "it holds a pointer or a reference to a function, or a pointer to a member function.  The "
                   "recipient runs the target, which the walk cannot read, and the target can reach a token or an "
                   "endpoint.  If the target reaches no token and no endpoint, state the class that holds it as "
                   "data with a member type session_payload_is_data.  The statement admits only such pointers: "
                   "each token, proof and endpoint of the class still counts";
        default:
            break;
    }
    return "";
}

[[nodiscard]] consteval ::foundation::reflect::ConstevalText payload_refusal_text(PayloadVerdict verdict) {
    ::foundation::reflect::ConstevalText text;
    if (verdict.refusal == PayloadRefusal::None) return text;
    text.append("fixy::session::diagnostic [Payload_Refused]: the payload cannot travel on a session channel, "
                "because ");
    ::foundation::core::append_text(text, payload_refusal_reason(verdict.refusal));
    text.append(".  The refused type: ");
    text.append_display_string(verdict.refused_type);
    return text;
}

// ── The gates ───────────────────────────────────────────────────────
//
// A gate holds the text of a compile error, and a public spelling reads
// its member holds beside the facts.  A specialization of a gate can drop
// the text, or set holds to false, which refuses more.  It cannot admit a
// payload, because each verdict reads the facts.

// A class that is only declared is a compile error and not a refusal
// value.  A unit that defines the class gives a different verdict, and a
// program must not hold two verdicts on one type.
template <class P>
struct payload_readable_gate {
    static constexpr PayloadFacts facts = payload_facts_of(^^P);
    static_assert(facts.refusal != PayloadRefusal::IncompleteType,
                  ::foundation::core::build_message(payload_refusal_text(PayloadVerdict{facts.refusal,
                                                                                        facts.refused_type})));
    static constexpr bool holds = true;
};

// A payload that the walk refuses is a compile error where a caller needs
// its sets.
template <class P>
struct payload_admitted_gate {
    static constexpr PayloadFacts facts = payload_facts_of(^^P);
    static_assert(payload_readable_gate<P>::holds);
    static_assert(facts.refusal == PayloadRefusal::None,
                  ::foundation::core::build_message(payload_refusal_text(PayloadVerdict{facts.refusal,
                                                                                        facts.refused_type})));
    static constexpr bool holds = true;
};

// True when the walk accepts the payload.
[[nodiscard]] consteval bool payload_is_admitted(std::meta::info payload) {
    return payload_facts_of(payload).refusal == PayloadRefusal::None;
}

// True when the walk accepts the payload, and it moves, lends or releases
// nothing and carries no share.
[[nodiscard]] consteval bool payload_is_plain(std::meta::info payload) {
    const PayloadFacts facts = payload_facts_of(payload);
    return facts.refusal == PayloadRefusal::None && std::meta::template_arguments_of(facts.sender_requires).empty()
        && std::meta::template_arguments_of(facts.receiver_gains).empty() && !facts.carries_share;
}

// The text of a refusal for the component that has no definition, or an empty
// text when there is none.  No check reads the text.
[[nodiscard]] consteval ::foundation::reflect::ConstevalText unreadable_component_text(std::meta::info type) {
    ::foundation::reflect::ConstevalText text;
    if (type == std::meta::info{}) return text;
    text.append("fixy::session::diagnostic [Payload_Delegation_Unreadable]: the payload reaches ");
    text.append_display_string(type);
    text.append(", which has no definition here, so the delegation query cannot read whether it holds a session "
                "endpoint.  Define it before the query, or send a payload that does not reach it.");
    return text;
}

// A class that the delegation query cannot read is a compile error and
// not a value.  A class can be complete in one translation unit and only
// declared in a different one, and a value would then differ between two
// units of one program.
template <class P>
struct delegation_readable_gate {
    static constexpr PayloadFacts facts = payload_facts_of(^^P);
    static_assert(facts.is_carrier_readable, ::foundation::core::build_message(unreadable_component_text(
                                                 facts.is_carrier_readable ? std::meta::info{} : facts.carrier_type)));
    static constexpr bool holds = true;
};

// The sets of an admitted payload, for the handle.  Each reads the facts,
// and no class template stands between the facts and the handle.
template <class P>
using sender_requires_t = [:payload_facts_of(^^P).sender_requires:];
template <class P>
using sender_gains_t = [:payload_facts_of(^^P).sender_gains:];
template <class P>
using receiver_requires_t = [:payload_facts_of(^^P).receiver_requires:];
template <class P>
using receiver_gains_t = [:payload_facts_of(^^P).receiver_gains:];

}  // namespace detail

// ── The classification predicates ───────────────────────────────────
//
// Each predicate is a concept over the facts, so no user specialization
// changes it.  A class template of the same name is the one-argument
// form that an armed cell reads.  It reads the concept, and no verdict of
// the session layer reads it.

// True when the walk accepts the payload.  A refused payload answers
// false here, and the refusal text comes from payload_perm_delta.
template <class P>
concept is_permission_classified_v = detail::payload_readable_gate<P>::holds && detail::payload_is_admitted(^^P);

template <class P>
struct is_permission_classified : std::bool_constant<is_permission_classified_v<P>> {};

}  // namespace fixy::session
