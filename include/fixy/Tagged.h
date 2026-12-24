#pragma once

// Tagged<T, Tag> carries PROVENANCE, not VALIDATION.  `Tagged<T, Src>`
// asserts that somebody wrote the tag Src on this value.  It does not
// assert that the value passed any check, because nothing here runs
// one.  When a value must carry a CHECKED property rather than a
// provenance mark, the type for that is Refined<Pred, T>, whose
// constructor evaluates Pred.  Compose the two when both are wanted:
// Tagged<Refined<Pred, T>, Src>.
//
// The one door is mint_tagged<Tag>(value), and it opens only for a tag
// that names where a value came from.  A tag that names a check that ran
// (Sanitized, Verified and the others that a discharge edge of the catalog
// below enters) is EARNED, and only retag along that edge reaches it.  The
// catalog decides which tags are earned, by reflection, so no second list
// states it.  A keyed tag (KeyedTag) is earned too, and it lives beside the
// door of its check: only the keyed retag reaches it, with a key that only
// that door can write.  A ForeignText, the text of a foreign ABI,
// takes only a tag that an edge takes into Sanitized (BoundaryTag), so no
// foreign text carries the tag of an internal source.
//
// The constructor is not public, so no
// caller can write `Tagged<T, Src>{raw}` around a hand-built aggregate
// and get a value that looks the same as one that a validating factory
// produced.  This matters most for the `Declared*` alias family, whose
// names read like a guarantee although some of their factories only
// wrap and do no check.  A closed constructor does not turn a provenance
// mark into a check, but it makes each construction a named call that a
// search finds.  The wrapper also has no mutable accessor, through which
// a Sanitized tag could wrap a value that nobody sanitized.
//
// The default constructor is the second door, and it exists only to
// let a member or a slot start empty before a door fills it.  A
// default-constructed Tagged holds T{} under its tag, and the tag is
// then a claim about nothing.  Product members need it, such as the
// device capability of BackgroundThread, the hash of the grad_fn of a
// TensorMeta and the timestamp of a PTP sample.  An earned tag has no
// such door (the default constructor below), so no default value of it
// claims that a check passed.  The door stays for those members.
//
// mint_tagged is the named factory, but it is not true that one
// `mint_` search finds every authorization point in the tree.  The
// factories that produce a Declared* value are also named declare_*,
// admit_*, validate_*, plan_*, query_*, and several one-offs
// (recommend_cc, eligibility_check, fallback_dispatch, open_stream,
// ptp_status_from_daemon_report).  A `mint_` grep finds roughly half
// of them.  To enumerate the authorization surface, search the alias
// names (`Declared`), not the factory prefix.
//
// A validator opens a value from a boundary: validate<V>(std::move(value))
// gives the value that the check of V admits, under the tag that V earns.  The
// check is the validator, and the door only moves the payload into it and the
// result out of it.  So the value holds only what the check gives.  A tag that
// states it (ValidatorOnlyTag, source::External) has no other door: no read
// of the payload, no compare and no retag out of the tag.  A careless reader
// of bytes from outside thus gets a compile error that names the validator.
//
// The one catalog below also holds the path and architecture edges.
// The tag namespaces live in fixy/Tags.h.

#include <fixy/GradedFacade.h>
#include <fixy/Tags.h>
#include <foundation/Lifetime.h>
#include <foundation/Platform.h>
#include <foundation/algebra/Graded.h>
#include <foundation/algebra/lattices/TrustLattice.h>
#include <foundation/core/ByteMarks.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/Text.h>
#include <foundation/core/TypeParts.h>
#include <foundation/diag/FailClosed.h>
#include <foundation/reflect/Instance.h>
#include <foundation/reflect/ReflectionList.h>

#include <concepts>
#include <cstddef>
#include <meta>
#include <type_traits>
#include <utility>

// Every tag transition is rejected unless an edge below admits it.
// Fail-closed is the point: an open-by-default policy would silently
// permit laundering untrusted input into a Sanitized tag, which is
// exactly the bug the phantom axis exists to catch.  Closing by default
// makes this namespace the single source of truth.
//
// Each edge admits exactly one transition, and each carries the name
// of the validator that discharges it.  That validator is the
// safety-bearing component.  The retag is only the type-level record
// that it ran.
//
// Adding an edge here is a security review.  The discipline has three
// parts, and the assertions after the class derive each one from this
// namespace rather than restating it per edge.  Group by tag family
// and never admit a cross-family edge, because laundering across
// orthogonal axes confounds what the phantom means.  List shorter
// transitions first.  Leave every inverse direction to the fail-closed
// default: the relation is a one-way ratchet.
//
// Trust is a one-way ratchet.  Assumed is a sibling precondition that
// discharges into Verified once the assumption is checked.
namespace fixy::tags::admitted_retags {

// Discharge: test suite ran and passed against this value.
inline constexpr ::foundation::fail_closed::edge<trust::Unverified, trust::Tested> unverified_to_tested{};
// Discharge: formal proof / cryptographic verification completed.
inline constexpr ::foundation::fail_closed::edge<trust::Unverified, trust::Verified> unverified_to_verified{};
// Discharge: proof obligation discharged on top of test coverage.
inline constexpr ::foundation::fail_closed::edge<trust::Tested, trust::Verified> tested_to_verified{};
// Discharge: the precondition it rested on is now checked.
inline constexpr ::foundation::fail_closed::edge<trust::Assumed, trust::Verified> assumed_to_verified{};
// Discharge: an axiom statement was authored about this value.  The
// retag site names the holder of that responsibility.
inline constexpr ::foundation::fail_closed::edge<trust::Unverified, trust::Assumed> unverified_to_assumed{};

// The two edges out of External name the tags that a validator of a value
// from outside earns.  External takes no retag (ValidatorOnlyTag), so only the
// check of a validator crosses them (validate).
//
// Discharge: input sanitizer at the trust boundary accepted bytes.
inline constexpr ::foundation::fail_closed::edge<source::External, source::Sanitized> external_to_sanitized{};
// Discharge: end-to-end integrity check (xxHash64 trailer, etc.)
// recomputed at receiver and matched the wire value.
inline constexpr ::foundation::fail_closed::edge<source::External, source::IntegrityVerified>
    external_to_integrity_verified{};
// Discharge: sanitized value additionally passes integrity check.  The
// two predicates compose (sanitized AND integrity-verified).
inline constexpr ::foundation::fail_closed::edge<source::Sanitized, source::IntegrityVerified>
    sanitized_to_integrity_verified{};
// Discharge: user-supplied value passed the input sanitizer.
inline constexpr ::foundation::fail_closed::edge<source::FromUser, source::Sanitized> from_user_to_sanitized{};
// Discharge: the recording pipeline closed the trace, which admits the
// value into validated persistent state.
inline constexpr ::foundation::fail_closed::edge<source::Recorded, source::Loaded> recorded_to_loaded{};
// Discharge: the row passed schema validation, which enforces
// well-formedness of every field before the row is admitted.
inline constexpr ::foundation::fail_closed::edge<source::FromDb, source::Sanitized> from_db_to_sanitized{};
// Discharge: the config parser ran its schema and range check at load
// time.
inline constexpr ::foundation::fail_closed::edge<source::FromConfig, source::Sanitized> from_config_to_sanitized{};
// Discharge: the adapter marshalling the call ran the sanitizer on the
// opaque value before admitting it.
inline constexpr ::foundation::fail_closed::edge<source::ABIBoundary, source::Sanitized> abi_boundary_to_sanitized{};
// Discharge: the persisted value additionally passed the
// integrity-check predicate.  The two claims compose.
inline constexpr ::foundation::fail_closed::edge<source::Loaded, source::IntegrityVerified>
    loaded_to_integrity_verified{};
// Discharge: replay produced a deterministic value matching the
// recorded checkpoint.  This is the read side of the same discharge
// that Recorded to Loaded gates on the write side.
inline constexpr ::foundation::fail_closed::edge<source::Replayed, source::Loaded> replayed_to_loaded{};
// Discharge: the recorded value additionally passed the integrity check
// taken at trace close.
inline constexpr ::foundation::fail_closed::edge<source::Recorded, source::IntegrityVerified>
    recorded_to_integrity_verified{};

// These admittances permit the type transition only.  They do not
// witness that a sanitize pass ran.  Discharging that obligation is the
// caller's.  CipherPath has no edge: its bytes never crossed an
// untrusted boundary, the directory-anchored open helpers trust it
// directly, and keeping it out of the three external lanes is what
// stops operator-supplied bytes from reaching those helpers.
inline constexpr ::foundation::fail_closed::edge<source::FromUserPath, source::Sanitized> from_user_path_to_sanitized{};
inline constexpr ::foundation::fail_closed::edge<source::FromEnvPath, source::Sanitized> from_env_path_to_sanitized{};
inline constexpr ::foundation::fail_closed::edge<source::FromConfigPath, source::Sanitized>
    from_config_path_to_sanitized{};

// Portable into x86 and Portable into ARM are sound weakenings.  x86
// into Portable is a false widening, because x86 code faults on ARM,
// and relabelling x86 as ARM or ARM as x86 stays rejected: both stay
// with the fail-closed default.
inline constexpr ::foundation::fail_closed::edge<source::PortablePinned, source::X86Pinned>
    portable_pinned_to_x86_pinned{};
inline constexpr ::foundation::fail_closed::edge<source::PortablePinned, source::ArmPinned>
    portable_pinned_to_arm_pinned{};

// Every read counts the members against this seal, so a member that
// another file adds stops the build rather than widening the relation.
inline constexpr ::foundation::fail_closed::seal sealed{.members = 21};
}  // namespace fixy::tags::admitted_retags

namespace fixy {

namespace detail::keyed_tag {

// True when the class reflected by type declares a constructor that code
// outside the class can call: a public constructor that is not deleted.  The
// walk reads the members that an unprivileged context sees, which are the
// public ones.  The traits of the caller below see the implicit
// constructors, and this walk sees each constructor that the class
// declares.  Complexity: linear in the public members of the class.
[[nodiscard]] consteval bool has_public_constructor(std::meta::info type) {
    const ::foundation::reflect::ReflectionList members =
        ::foundation::reflect::reflection_list(std::meta::members_of(type, std::meta::access_context::unprivileged()));
    for (std::size_t index = 0; index < members.size(); ++index) {
        const std::meta::info member = members[index];
        if (std::meta::is_constructor(member) && !std::meta::is_deleted(member)) return true;
    }
    return false;
}

}  // namespace detail::keyed_tag

// The key of a keyed tag: a class that only its friends can build.  It has
// no public constructor, it cannot copy or move, and it is no aggregate.  So
// a friend writes a key only as a prvalue at the call of the keyed retag,
// and no code keeps a key or lends one.
template <typename Key>
concept RetagKeyType = std::is_class_v<Key> && !std::is_aggregate_v<Key> && !std::is_default_constructible_v<Key>
                    && !std::is_copy_constructible_v<Key> && !std::is_move_constructible_v<Key>
                    && !detail::keyed_tag::has_public_constructor(^^Key);

// True when a tag names a key, with the member type retag_key.
template <typename Tag>
concept DeclaresRetagKey = requires { typename Tag::retag_key; };

// A keyed tag: an earned tag that lives beside the door of its check, in the
// layer of that door.  It names two member types:
//   retag_key    the key, whose friends are the doors of the check
//   earned_from  the one tag that the keyed retag takes, a tag with no key
// No edge of the catalog enters a keyed tag.  The key is its admission, so
// only a door of the check moves a value under it.
template <typename Tag>
concept DeclaresEarnedFrom = requires { typename Tag::earned_from; };

template <typename Tag>
concept KeyedTag =
    std::is_class_v<Tag> && DeclaresRetagKey<Tag> && RetagKeyType<typename Tag::retag_key> && DeclaresEarnedFrom<Tag>
    && std::is_class_v<typename Tag::earned_from> && !DeclaresRetagKey<typename Tag::earned_from>;

// A keyed tag whose payload drops to its value type in the order of the
// payloads of a session (fixy/session/Subtype.h).  The tag states the drop
// with the member type drops_to, and void is the one value: a Tagged of the
// tag drops to its value, as an edge to void of droppable_tags gives an
// unkeyed tag.  A keyed tag with no drops_to does not drop.
template <typename Tag>
concept DeclaresDrop = requires { typename Tag::drops_to; };

template <typename Tag>
concept KeyedTagDropsToValue = KeyedTag<Tag> && DeclaresDrop<Tag> && std::is_void_v<typename Tag::drops_to>;

// Identity is a no-op transition, admitted unconditionally so generic
// code that re-asserts the tag it already holds does not trip the gate.
// Every other pair is answered by the catalog and nothing else: there
// is no primary template to specialize, so a foreign translation unit
// cannot admit an edge by reopening a trait.  No pair enters a keyed tag,
// also if an edge of the catalog named one: the keyed retag below is its
// one door.
template <typename From, typename To>
concept RetagAllowed =
    std::is_same_v<From, To>
    || (!DeclaresRetagKey<To> && ::foundation::fail_closed::Admitted<^^tags::admitted_retags, From, To>);

// The trait spelling of the same answer, for a reader that asks the
// question as a value.  It is a view of RetagAllowed and carries no
// authority of its own: retag() consults the concept, so a
// specialization of this struct written elsewhere admits nothing.
template <typename From, typename To>
struct retag_policy {
    static constexpr bool allowed = RetagAllowed<From, To>;
};

// A tag that only a validator opens: the tag states it with the member type
// opened_only_by_validator (source::External).  A Tagged of such a tag gives
// no read of its payload (value(), into(), ==) and takes no retag out of the
// tag, so validate is its one door.  The catalog keeps the edges out of such a
// tag, because they name the tags that a validator of it earns.
template <typename Tag>
concept ValidatorOnlyTag = requires { typename Tag::opened_only_by_validator; };

// True when retag moves a value from From to To: the catalog admits the edge,
// and From is no tag that only a validator opens.  Identity moves each value,
// because it opens nothing.
template <typename From, typename To>
concept RetagOpens = RetagAllowed<From, To> && (std::is_same_v<From, To> || !ValidatorOnlyTag<From>);

// A tag is a class.  A tag that names a key is a keyed tag in full, so a
// key with a public constructor makes no tag at all, and no mintable one.
template <typename Tag>
concept ValidTaggedTag = std::is_class_v<Tag> && (!DeclaresRetagKey<Tag> || KeyedTag<Tag>);

namespace detail::earned_tag {

// True when an edge of the catalog enters Tag from a different tag, and
// the edge is a discharge: the two ends are not two specializations of
// one tag template.  Such a tag is EARNED.  It names a check that ran
// (a sanitizer, an integrity check, a proof, the adapter checks), so the
// only honest way to reach it is to cross the edge that records the
// check, from a tag that names where the value came from.
//
// An edge between two specializations of one tag template changes a
// parameter of the same claim and records no check.  The architecture
// pins are the case: PortablePinned into X86Pinned narrows where the
// value may run.  A value that is pinned to x86 from the start is minted
// as X86Pinned, because claiming Portable first would be the stronger,
// false claim.
//
// The answer is read off the catalog by reflection, so a new discharge
// edge makes its target earned with no second list to keep in step.  The
// function is not a template, so no translation unit can specialize an
// answer.  Complexity: linear in the number of edges of the catalog.
[[nodiscard]] consteval bool is_earned(std::meta::info tag_type) {
    const ::foundation::fail_closed::edge_list edges = ::foundation::fail_closed::edges_of(^^tags::admitted_retags);
    const std::meta::info tag = std::meta::dealias(tag_type);
    for (std::size_t index = 0; index < edges.size(); ++index) {
        const ::foundation::fail_closed::edge_ends ends = edges[index];
        if (ends.to != tag || ends.from == tag) continue;
        const bool reparameterizes_one_template = std::meta::has_template_arguments(ends.from)
                                               && std::meta::has_template_arguments(ends.to)
                                               && std::meta::template_of(ends.from) == std::meta::template_of(ends.to);
        if (!reparameterizes_one_template) return true;
    }
    return false;
}

}  // namespace detail::earned_tag

// A tag that a value may carry from the moment it is built: it names
// where the value came from, or it is reached from no other tag.  An
// earned tag is not mintable.  It is reached only by retag along its
// discharge edge, so every value under it passed through a retag call
// that names the edge.  A keyed tag is not mintable either.  Only the keyed
// retag reaches it, with the key of its check.
template <typename Tag>
concept MintableTag = ValidTaggedTag<Tag> && (!detail::earned_tag::is_earned(^^Tag)) && !DeclaresRetagKey<Tag>;

// A tag of a value from outside the process: a mintable tag that an edge of
// the catalog takes into Sanitized.  The input sanitizer discharges such a
// tag, so the tag names a place where data from outside enters the process:
// External, ABIBoundary, FromUser, the path tags and the others.
// FromInternal and each tag of a value that the program made have no such
// edge.  Sanitized itself is earned, so it is no mintable tag.  A text that
// a foreign ABI gives takes only such a tag (mint_tagged of a ForeignText
// below).
template <typename Tag>
concept BoundaryTag = MintableTag<Tag> && RetagAllowed<Tag, tags::source::Sanitized>;

// A tag and a value that the factory mint_tagged admits: a mintable tag, and
// a value that is no ForeignText.  A ForeignText takes its tag at its own
// door below, which admits only a BoundaryTag, so no foreign text carries
// the tag of an internal source.
template <typename Tag, typename T>
concept MintableTagOf = MintableTag<Tag> && !std::same_as<std::remove_cvref_t<T>, ::foundation::core::ForeignText>;

template <typename T, typename Tag>
class Tagged;

// The constructor is private, so this factory and retag are the door.
// The factory admits only a mintable tag.  An earned tag, such as
// Sanitized, Verified or Validated, comes from retag and from nothing
// else.
template <typename Tag, typename T>
    requires MintableTagOf<Tag, T> && (!std::is_reference_v<T>)
[[nodiscard]] constexpr Tagged<T, Tag> mint_tagged(T value) noexcept(std::is_nothrow_move_constructible_v<T>);

// The tag of an object that the caller holds, by reference.  The tag names
// the object, so it lives no longer than the object, and the deleted
// overload refuses a temporary, which ends at the end of the full expression.
template <typename Tag, typename T>
    requires MintableTagOf<Tag, T> && std::is_lvalue_reference_v<T>
[[nodiscard]] constexpr Tagged<T, Tag> mint_tagged(std::remove_reference_t<T>& value CRUCIBLE_LIFETIMEBOUND) noexcept;
template <typename Tag, typename T>
    requires MintableTagOf<Tag, T> && std::is_lvalue_reference_v<T>
void mint_tagged(std::remove_reference_t<T>&& value) =
    delete("the tag names its object by reference, and a temporary object ends at the end of the full expression");

// Moves the value under a new tag along an admitted edge.  The member
// form Tagged::retag<To>() forwards here.
template <typename To, typename T, typename From>
    requires RetagOpens<From, To>
[[nodiscard]] constexpr Tagged<T, To> retag(Tagged<T, From>&& tagged) noexcept(std::is_nothrow_move_constructible_v<T>);

// A tag that only a validator opens takes no retag out of it.  The deleted
// door gives the reason at the call.
template <typename To, typename T, typename From>
    requires ValidatorOnlyTag<From> && (!std::is_same_v<From, To>)
void retag(Tagged<T, From>&& tagged) =
    delete("[Tagged_ValidatorOnly] a value from outside the process takes no retag before a check: open it with "
           "fixy::validate<V>(std::move(value)), where V is the validator of its format and earns the tag");

// Moves the value under a keyed tag, from the tag that it is earned from.
// The key cannot copy or move, so the caller writes it as a prvalue at the
// call: ::fixy::retag<To>(std::move(tagged), Key{}).  Only a friend of the
// key can write Key{}, so only a door of the check reaches the tag, and the
// key has no name that a door could lend.  There is no member form, because
// a member cannot pass on a key that cannot move.  O(1).
template <typename To, typename T>
    requires KeyedTag<To>
[[nodiscard]] constexpr Tagged<T, To>
retag(Tagged<T, typename To::earned_from>&& tagged,
      typename To::retag_key key) noexcept(std::is_nothrow_move_constructible_v<T>);

// ── The validator door ──────────────────────────────────────────────
//
// A validator is a class with two members.  The member type earned_tag names
// the tag that the check earns.  The static member check takes the payload as
// an rvalue and the context of the call, does not throw, and gives what the
// validator admits.  A check gives a Result of the admitted value and of the
// reason of a refusal.  A check that admits each payload, as the storage span
// of a tensor descriptor does, gives the admitted value itself.
//
// The earned tag is a tag that a discharge edge of the catalog enters from the
// tag of the value.  So a validator of a value from outside earns Sanitized or
// IntegrityVerified, and a search for `validate<` lists each door from a
// boundary.  A check that gives its payload back unchanged opens the value
// with no check, and the name of its validator is the place that states it.

// The value that the check of V gives for a payload T and a context.
template <typename V, typename T, typename... Context>
using validator_check_t = decltype(V::check(std::declval<T>(), std::declval<Context>()...));

// A validator of a payload T in a context: a class with the member type
// earned_tag and a static check that takes the payload as an rvalue and the
// context, does not throw, and gives an object that is not const.
template <typename V, typename T, typename... Context>
concept ValidatorOf =
    std::is_class_v<V> && requires { typename V::earned_tag; } && requires(T&& payload, Context&&... context) {
        { V::check(static_cast<T&&>(payload), static_cast<Context&&>(context)...) } noexcept;
    } && std::is_object_v<validator_check_t<V, T, Context...>> && !std::is_const_v<validator_check_t<V, T, Context...>>;

// True when a discharge edge of the catalog enters Tag (earned_tag::is_earned).
template <typename Tag>
concept EarnedTag = detail::earned_tag::is_earned(^^Tag);

// A validator that opens a value under the tag From: its earned tag is an
// earned tag that an edge of the catalog enters from From.  A value under the
// earned tag itself passes too, so a door can check again a value that it was
// given.  No edge enters a keyed tag, so no validator earns one.
template <typename V, typename From>
concept ValidatorEarnsFrom = std::is_class_v<typename V::earned_tag> && RetagAllowed<From, typename V::earned_tag>
                          && EarnedTag<typename V::earned_tag>;

// Opens a value under the tag From through the validator V.  The payload moves
// into the check of V with the context, and the result holds what the check
// gives, under the earned tag of V: a Result of a Tagged and of the reason of
// a refusal, or a Tagged for a check that admits each payload.  O(1), and the
// cost of the check.
template <typename V, typename T, typename From, typename... Context>
    requires ValidatorOf<V, T, Context...> && ValidatorEarnsFrom<V, From>
[[nodiscard]] constexpr auto validate(Tagged<T, From>&& raw, Context&&... context) noexcept;

// A Tagged under an earned tag must not be built from bytes, or
// std::bit_cast<Tagged<int, Sanitized>>(raw) forges the claim that the
// factory refuses.  So under an earned tag the two assignments are
// user-provided, and the class is not trivially copyable: bit_cast
// refuses it, and so does -Wclass-memaccess for a memcpy into it.  The
// copy and move constructors stay trivial, so the Itanium ABI still
// passes the value in a register.  The annotation refuses the checked
// lifetime start over bytes, for every tag.  A tag that names a source
// keeps a trivially copyable wrapper: a byte image that crosses a trust
// boundary arrives under such a tag and is checked again.  A Tagged holds its
// value and nothing else that borrows, so a Tagged<void*, Tag> is an address
// that no reader follows (stated_address of foundation/core/TypeParts.h).
// A Tagged is the one carrier of a source.  Its bytes come from outside the
// process exactly when its tag is a BoundaryTag, so the record of its bytes
// takes the source from the tag (outside_when of foundation/core/ByteMarks.h).
template <typename T, typename Tag>
class [[nodiscard]][[= ::foundation::lifetime::no_start_over_bytes{}]][[= ::foundation::core::equal_parts{}]]
                   [[= ::foundation::core::stated_address{}]][[= ::foundation::core::outside_when<BoundaryTag<Tag>>{}]]
    Tagged : public graded_facade<::foundation::algebra::ModalityKind::RelativeMonad,
                                  ::foundation::algebra::lattices::TrustLattice<Tag>, T> {
public:
    using tag_type = Tag;

    // value_type, modality and the two name forwarders arrive from
    // graded_facade.  The base is dependent, so the two names this
    // class body uses unqualified are re-declared here rather than
    // found by lookup.
    using facade_ = graded_facade<::foundation::algebra::ModalityKind::RelativeMonad,
                                  ::foundation::algebra::lattices::TrustLattice<Tag>, T>;
    using typename facade_::graded_type;
    using typename facade_::lattice_type;

private:
    graded_type impl_;

    using key_ = ::foundation::algebra::grade_key<Tagged>;

    constexpr explicit Tagged(T v) noexcept(std::is_nothrow_move_constructible_v<T>)
        : impl_{key_{}, std::move(v), typename lattice_type::element_type{}} {}

    template <typename S, typename U>
        requires MintableTagOf<S, U> && (!std::is_reference_v<U>)
    friend constexpr Tagged<U, S> mint_tagged(U value) noexcept(std::is_nothrow_move_constructible_v<U>);
    template <typename S, typename U>
        requires MintableTagOf<S, U> && std::is_lvalue_reference_v<U>
    friend constexpr Tagged<U, S> mint_tagged(std::remove_reference_t<U>& value) noexcept;

    template <typename To, typename U, typename From>
        requires RetagOpens<From, To>
    friend constexpr Tagged<U, To> retag(Tagged<U, From>&& tagged) noexcept(std::is_nothrow_move_constructible_v<U>);

    template <typename To, typename U>
        requires KeyedTag<To>
    friend constexpr Tagged<U, To> retag(Tagged<U, typename To::earned_from>&& tagged,
                                         typename To::retag_key key) noexcept(std::is_nothrow_move_constructible_v<U>);

    template <typename V, typename U, typename From, typename... Context>
        requires ValidatorOf<V, U, Context...> && ValidatorEarnsFrom<V, From>
    friend constexpr auto validate(Tagged<U, From>&& raw, Context&&... context) noexcept;

    // A tag that names a key with a public constructor makes no Tagged.
    static_assert(ValidTaggedTag<Tag>,
                  "a tag is a class, and a tag that names a retag_key is a KeyedTag: a key with no public "
                  "constructor, no copy and no move, and an earned_from tag with no key");

public:
    // The second door: an empty slot before any of an array's slots is
    // filled.  The explicit constructor stays the only way to
    // materialise a non-default value, which keeps every
    // provenance-bearing construction site a deliberate call.  The door
    // is shut for an earned tag: a default Tagged<T, Verified> would
    // claim that a check passed on a T{} that no check ever saw.
    constexpr Tagged() noexcept(std::is_nothrow_default_constructible_v<T> && std::is_nothrow_move_constructible_v<T>)
        requires std::default_initializable<T> && MintableTag<Tag>
        : impl_{key_{}, T{}, typename lattice_type::element_type{}} {}

    constexpr Tagged(const Tagged&) = default;
    constexpr Tagged(Tagged&&) = default;
    ~Tagged() = default;

    constexpr Tagged& operator=(const Tagged&)
        requires MintableTag<Tag>
    = default;
    constexpr Tagged& operator=(Tagged&&)
        requires MintableTag<Tag>
    = default;

    constexpr Tagged& operator=(const Tagged& other) noexcept(std::is_nothrow_copy_assignable_v<T>)
        requires(!MintableTag<Tag>) && std::is_copy_assignable_v<T>
    {
        impl_ = other.impl_;
        return *this;
    }
    constexpr Tagged& operator=(Tagged&& other) noexcept(std::is_nothrow_move_assignable_v<T>)
        requires(!MintableTag<Tag>) && std::is_move_assignable_v<T>
    {
        impl_ = std::move(other.impl_);
        return *this;
    }

    // A tag that only a validator opens gives no read of the payload: each
    // read below has a deleted twin for it, which gives the reason at the call.
    [[nodiscard]] constexpr const T& value() const noexcept
        requires(!ValidatorOnlyTag<Tag>)
    {
        return impl_.peek();
    }
    const T& value() const
        requires ValidatorOnlyTag<Tag>
    = delete("[Tagged_ValidatorOnly] a value from outside the process has no read before a check: open it with "
             "fixy::validate<V>(std::move(value)), where V is the validator of its format, and read what V gives");

    // Two values under one tag are equal when their values are equal by
    // equal of the Protocol family (foundation/core/Equatable.h).  A Tagged
    // of a pointer compares the addresses, so a record that holds one, such
    // as the data pointer of a tensor, derives its equality.  A Tagged under
    // another tag has another type and no compare.  A compare reads the two
    // payloads, so a tag that only a validator opens has none.
    [[nodiscard]] friend constexpr bool operator==(Tagged const& left, Tagged const& right) noexcept
        requires ::foundation::core::Equatable<T> && (!ValidatorOnlyTag<Tag>)
    {
        return ::foundation::core::equal(left.value(), right.value());
    }
    friend bool operator==(Tagged const& left, Tagged const& right)
        requires ValidatorOnlyTag<Tag>
    = delete("[Tagged_ValidatorOnly] a compare reads the two values from outside the process before a check: open "
             "each one with fixy::validate<V>(std::move(value)), and compare what V gives");

    // There is no value_mut().  The substrate admits mutation for an
    // empty grade, and this grade is empty, but a mutable reference
    // would let a Sanitized tag wrap a value nobody sanitized.  A change
    // is into(), the change, and a fresh mint under the tag the changed
    // value has earned.

    template <typename NewTag>
        requires RetagOpens<Tag, NewTag>
    [[nodiscard]] constexpr Tagged<T, NewTag> retag() && noexcept(std::is_nothrow_move_constructible_v<T>) {
        return ::fixy::retag<NewTag>(std::move(*this));
    }
    template <typename NewTag>
        requires ValidatorOnlyTag<Tag> && (!std::is_same_v<Tag, NewTag>)
    Tagged<T, NewTag> retag() && =
        delete("[Tagged_ValidatorOnly] a value from outside the process takes no retag before a check: open it with "
               "fixy::validate<V>(std::move(value)), where V is the validator of its format and earns the tag");

    [[nodiscard]] constexpr T into() && noexcept(std::is_nothrow_move_constructible_v<T>)
        requires(!ValidatorOnlyTag<Tag>)
    {
        return std::move(impl_).consume();
    }
    T into() &&
        requires ValidatorOnlyTag<Tag>
    = delete("[Tagged_ValidatorOnly] a value from outside the process has no read before a check: open it with "
             "fixy::validate<V>(std::move(value)), where V is the validator of its format, and read what V gives");
};

template <typename Tag, typename T>
    requires MintableTagOf<Tag, T> && (!std::is_reference_v<T>)
[[nodiscard]] constexpr Tagged<T, Tag> mint_tagged(T value) noexcept(std::is_nothrow_move_constructible_v<T>) {
    return Tagged<T, Tag>{std::move(value)};
}

template <typename Tag, typename T>
    requires MintableTagOf<Tag, T> && std::is_lvalue_reference_v<T>
[[nodiscard]] constexpr Tagged<T, Tag> mint_tagged(std::remove_reference_t<T>& value CRUCIBLE_LIFETIMEBOUND) noexcept {
    return Tagged<T, Tag>{value};
}

// The characters of a foreign text under the tag of its boundary.  The tag is
// a BoundaryTag, so a foreign text never carries the tag of an internal
// source, and its characters reach Sanitized only through a validator.
template <typename Tag>
    requires BoundaryTag<Tag>
[[nodiscard]] constexpr Tagged<::foundation::core::TextView, Tag>
mint_tagged(::foundation::core::ForeignText text) noexcept {
    return mint_tagged<Tag>(text.characters());
}

// The two retags take the payload out of the substrate, because into() is
// deleted under a tag that only a validator opens: the identity retag of such
// a tag and the keyed retag from it move the payload and read none of it.
template <typename To, typename T, typename From>
    requires RetagOpens<From, To>
[[nodiscard]] constexpr Tagged<T, To>
retag(Tagged<T, From>&& tagged) noexcept(std::is_nothrow_move_constructible_v<T>) {
    return Tagged<T, To>{std::move(tagged.impl_).consume()};
}

template <typename To, typename T>
    requires KeyedTag<To>
[[nodiscard]] constexpr Tagged<T, To>
retag(Tagged<T, typename To::earned_from>&& tagged,
      [[maybe_unused]] typename To::retag_key key) noexcept(std::is_nothrow_move_constructible_v<T>) {
    return Tagged<T, To>{std::move(tagged.impl_).consume()};
}

// The two arms of a Result name its value type and its error type, which the
// reflection of the Result gives.  No trait gives them, so no unit can
// specialize the type that validate gives.  The door always inlines, so a
// check that inlines costs no call and no value in memory.
template <typename V, typename T, typename From, typename... Context>
    requires ValidatorOf<V, T, Context...> && ValidatorEarnsFrom<V, From>
[[nodiscard, gnu::always_inline]] constexpr auto validate(Tagged<T, From>&& raw, Context&&... context) noexcept {
    using Earned = typename V::earned_tag;
    using Checked = validator_check_t<V, T, Context...>;
    if constexpr (::foundation::reflect::IsInstanceOf<Checked, ^^::foundation::core::Result>) {
        using Admitted = [:std::meta::template_arguments_of(std::meta::dealias(^^Checked))[0]:];
        using Refusal = [:std::meta::template_arguments_of(std::meta::dealias(^^Checked))[1]:];
        using Validated = ::foundation::core::Result<Tagged<Admitted, Earned>, Refusal>;
        if constexpr (::foundation::core::HoldsNoBorrow<Validated>) {
            return V::check(std::move(raw.impl_).consume(), static_cast<Context&&>(context)...)
                .match(
                    [](Admitted admitted) noexcept {
                        return Validated{Tagged<Admitted, Earned>{static_cast<Admitted&&>(admitted)}};
                    },
                    [](Refusal refusal) noexcept {
                        return Validated{::foundation::core::err(static_cast<Refusal&&>(refusal))};
                    });
        } else {
            // An admitted value that holds a borrow, such as a view of the text
            // that the check read, leaves the named Result as a copy.  The
            // borrow names the bytes of the boundary, not the Result.
            const Checked checked = V::check(std::move(raw.impl_).consume(), static_cast<Context&&>(context)...);
            return checked.match(
                [](Admitted admitted) noexcept {
                    return Validated{Tagged<Admitted, Earned>{static_cast<Admitted&&>(admitted)}};
                },
                [](Refusal refusal) noexcept {
                    return Validated{::foundation::core::err(static_cast<Refusal&&>(refusal))};
                });
        }
    } else {
        return Tagged<Checked, Earned>{V::check(std::move(raw.impl_).consume(), static_cast<Context&&>(context)...)};
    }
}

// True when T, with its references and qualifiers removed, is a Tagged.
// One reflection query answers it, so there is no primary-plus-
// specialization ladder to keep in step with the class.  The concept is
// the question.  The value spelling is derived from it and read by
// nothing that gates.

template <typename T>
concept IsTagged = ::foundation::reflect::IsInstanceOf<T, ^^Tagged>;

template <typename T>
inline constexpr bool is_tagged_v = IsTagged<T>;

// These two tags must never gain an edge.  They exist only to witness
// the fail-closed default, and they sit outside every production tag
// namespace so application code cannot reach them.
namespace detail::retag_sentinel {
struct NeverFrom {};
struct NeverTo {};
}  // namespace detail::retag_sentinel

// The number of edges of the catalog.  It is a literal, so that no
// includer walks the namespace.  The check file of this header derives the
// count from the namespace and pins this literal to it, so a new edge is a
// reviewed two-place edit.
inline constexpr std::size_t admitted_retag_count = 21;

}  // namespace fixy
