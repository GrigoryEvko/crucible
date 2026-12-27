#pragma once

// A binding and what it promises on each of the 33 axes.
//
// `fn<T, Atoms...>` carries a value of type T and, for every axis, a
// grade.  An atom in the pack sets the grade on its axis.  An axis the
// pack does not mention takes its strict pole, silently.  That last
// word is the whole design: `fn<int>` is a legal binding meaning
// "strictest on all 33 axes", and every atom the author writes relaxes
// exactly one axis away from strict.
//
// There is no engagement tier.  A marker that accepts the default on
// each axis the pack does not mention would make the shortest honest
// binding name 32 axes it has nothing to say about.  With 33 axes that
// is not a discipline, it is a tax, and such a marker carries no
// information, because it cannot say anything but "default".
//
// The resolver is one fold and not 45 specializations, and it is
// fixy::collision::grades in fixy/Collision.h, which the collision rules
// read too.  A request for the grade on an axis walks the pack one time
// and takes the entry whose axis agrees, or the strict pole of the axis
// when no entry agrees.  An axis added to the enum takes no edit here,
// and an atom takes no edit other than its own declaration.

#include <fixy/Atom.h>
#include <fixy/Axis.h>
#include <fixy/Reject.h>
#include <fixy/Tags.h>
#include <fixy/atoms/Syscall.h>
#include <foundation/ByteSeal.h>
#include <foundation/Platform.h>
#include <foundation/core/BuildText.h>
#include <foundation/core/Fatal.h>
#include <foundation/diag/RowHash.h>
#include <foundation/effects/Ctx.h>
#include <foundation/reflect/Hash.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/ReflectionList.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace fixy {

// Declared before the recognisers below, because the role gate names an
// fn specialization and the class body names the role gate.
template <class Type, class... Atoms>
class fn;

namespace detail::ctad {

// Deducing to this rather than failing outright is deliberate.  With no
// guide at all, `fixy::fn{42}` stops at "no viable deduction guide",
// which names no remedy.  Routing the deduction here reaches the tier-0
// assertion, which names the mint factories.
struct fn_ctad_blocked_use_mint_fn final {};

}  // namespace detail::ctad

// ---------------------------------------------------------------------
// Recognising a binding, and recognising a role.

template <class>
struct is_fn : std::false_type {};

template <class T, class... Atoms>
struct is_fn<fn<T, Atoms...>> : std::true_type {};

template <class F>
inline constexpr bool is_fn_v = is_fn<std::remove_cvref_t<F>>::value;

namespace detail::role {

template <class F>
struct is_accepted_fn : std::false_type {};

template <class T, class... Atoms>
struct is_accepted_fn<fn<T, Atoms...>> : std::bool_constant<IsAccepted<T, Atoms...>> {};

}  // namespace detail::role

namespace detail::refinement {

// The predicate that a pack states on the Refinement axis, or the
// reflection of void when the pack states none.  The grade comes from
// fixy::collision::grades, as the refinement tier of fixy/Reject.h reads it.
template <class... Atoms>
[[nodiscard]] consteval std::meta::info stated_predicate_() noexcept {
    using Grade = typename ::fixy::collision::grades<Atoms...>::template on<Axis::Refinement>;
    return ::fixy::atom::refinement_predicate_of(^^Grade);
}

// True when the pack states the predicate of the type Predicate, the
// predicate_type of a Refined (fixy/Refined.h).
template <class Predicate, class... Atoms>
[[nodiscard]] consteval bool states_predicate_type_() noexcept {
    return stated_predicate_<Atoms...>() == std::meta::dealias(^^std::remove_cvref_t<Predicate>);
}

// True when Proof is a Refined of fixy/Refined.h: an instance of the class
// template fixy::Refinement that is not sealed.  The test names the template
// by reflection, so this header needs no declaration of it, and it does not
// include fixy/Refined.h with the graded headers of foundation/algebra.
template <class Proof>
[[nodiscard]] consteval bool is_refined_proof_() noexcept {
    constexpr std::meta::info type = std::meta::dealias(^^Proof);
    if constexpr (!std::meta::is_class_type(type) || !std::meta::has_template_arguments(type)) {
        return false;
    } else {
        constexpr std::meta::info general = std::meta::template_of(type);
        if constexpr (!::foundation::reflect::has_identifier_named(general, "Refinement")
                      || std::meta::parent_of(general) != ^^::fixy) {
            return false;
        } else {
            return !Proof::is_sealed;
        }
    }
}

// Oracle of the proof
//   A Refined is the proof of its predicate, so a mint of a refined pack runs
//   no check in Release.  mint_refined_trusted builds a Refined with no call
//   of the predicate, so a false proof can reach the mint.  A test build
//   (has_test_oracles of foundation/Platform.h) runs the predicate in the mint
//   as a test oracle, and a false proof ends the process.
[[noreturn]] CRUCIBLE_COLD inline void report_false_proof_() noexcept {
    ::foundation::core::fatal(
        "fixy::fn: the Refined of the mint fails the predicate of the pack, so a trusted mint made a false proof");
}

// True for refined_with, the one atom of the Refinement axis.  A pack with
// no such atom states no predicate.  The test reads only the types of the
// atoms, so it reads no grade, and it runs on a pack that the gate refuses
// too.
template <class Atom>
inline constexpr bool is_refined_with_ = false;

template <class Pred>
inline constexpr bool is_refined_with_<::fixy::atom::refined_with<Pred>> = true;

template <class... Atoms>
inline constexpr bool names_refinement_ = (is_refined_with_<Atoms> || ...);

// The same two questions for a binding type, such as the fn that a role
// names.
template <class Binding>
inline constexpr bool binding_names_refinement_ = false;

template <class T, class... Atoms>
inline constexpr bool binding_names_refinement_<fn<T, Atoms...>> = names_refinement_<Atoms...>;

template <class Predicate, class Binding>
inline constexpr bool binding_states_predicate_type_ = false;

template <class Predicate, class T, class... Atoms>
inline constexpr bool binding_states_predicate_type_<Predicate, fn<T, Atoms...>> =
    states_predicate_type_<Predicate, Atoms...>();

// The payload and the predicate of a proof.  A Refined publishes the two as
// value_type and predicate_type.  The predicate of a refined pack is an empty
// class that has a default constructor (atom::IsRefinementPredicate), so a
// value of its type is the predicate of the proof.
template <class Proof>
using proved_payload_t = typename Proof::value_type;

template <class Proof>
using proved_predicate_t = std::remove_cvref_t<typename Proof::predicate_type>;

// True when Proof proves the predicate that the pack states, on the payload T.
template <class Proof, class T, class... Atoms>
[[nodiscard]] consteval bool proves_pack_() noexcept {
    if constexpr (!is_refined_proof_<Proof>()) {
        return false;
    } else {
        return std::is_same_v<proved_payload_t<Proof>, T>
            && states_predicate_type_<proved_predicate_t<Proof>, Atoms...>();
    }
}

// Runs the oracle on the value of a proof, and gives the value.
template <class Proof>
[[nodiscard]] constexpr proved_payload_t<Proof>
take_proved_(Proof&& proof) noexcept(std::is_nothrow_move_constructible_v<proved_payload_t<Proof>>) {
    if constexpr (::foundation::has_test_oracles) {
        if (!static_cast<bool>(proved_predicate_t<Proof>{}(proof.value()))) [[unlikely]] {
            report_false_proof_();
        }
    }
    return static_cast<Proof&&>(proof).into();
}

}  // namespace detail::refinement

// A binding of the gate whose pack states no refinement.  Its mint takes the
// payload.
template <class T, class... Atoms>
concept IsUnrefinedBinding = !detail::refinement::names_refinement_<Atoms...> && IsAccepted<T, Atoms...>;

// A proof for a binding of the gate whose pack states the predicate Pred
// (atom::refined_with): a Refined<Pred, T> of fixy/Refined.h.  Its own mint
// ran the predicate on the value, or its constant mint ran it at compile
// time.  So the type of the argument carries the fact, and the mint of the
// binding runs no check.
template <class Proof, class T, class... Atoms>
concept IsRefinedProofOf = IsAccepted<T, Atoms...> && detail::refinement::proves_pack_<Proof, T, Atoms...>();

// A role is an alias template naming one canonical pack, written in
// fixy/Role.h.  The gate asks that the alias lands on an fn the
// gate itself admits, so a role cannot smuggle a pack past the tiers.
template <template <class> class Role, class T>
concept IsRoleFor = is_fn_v<Role<T>> && detail::role::is_accepted_fn<Role<T>>::value;

// The two gates of a binding above, for a role.  The plain mint of a role
// deduces T from its argument, so a Refined argument gives a T that is a
// Refined.  The gate refuses a role that names a refinement before it asks
// the gate of the binding.  So the refinement tier never calls the predicate
// of a refined role on a Refined payload.
template <template <class> class Role, class T>
concept IsUnrefinedRoleFor = !detail::refinement::binding_names_refinement_<Role<T>> && IsRoleFor<Role, T>;

template <template <class> class Role, class Proof>
concept IsRefinedProofForRole =
    detail::refinement::is_refined_proof_<Proof>() && IsRoleFor<Role, detail::refinement::proved_payload_t<Proof>>
    && detail::refinement::binding_states_predicate_type_<detail::refinement::proved_predicate_t<Proof>,
                                                          Role<detail::refinement::proved_payload_t<Proof>>>;

namespace detail::resolve {

// The grade on one axis.  The Type axis has no pole, so its grade is the
// payload the binding names.  Every other axis resolves through
// fixy::collision::grades, the resolver that the collision rules and the
// corpus read, so a binding and its rules cannot resolve one pack two
// ways.  That resolver also holds the assertion that every axis is
// classified, and it refuses a value outside the enum.
template <Axis A, class T, class... Atoms>
[[nodiscard]] consteval std::meta::info grade_() noexcept {
    if constexpr (IsCallerSupplied<A>) {
        return ^^T;
    } else {
        using Grade = typename ::fixy::collision::grades<Atoms...>::template on<A>;
        return ^^Grade;
    }
}

}  // namespace detail::resolve

namespace detail::usage {

// True when a Usage grade lets a binding copy: the unrestricted grade copy,
// the erased grade ghost and the grade borrow of a view.  The linear grade
// of the strict pole, the affine grade and the grade of a capability use a
// binding at most once, so they give it no copy.
template <class Grade>
inline constexpr bool admits_copy_v =
    std::is_same_v<Grade, ::fixy::atom::copy> || std::is_same_v<Grade, ::fixy::atom::ghost>
    || std::is_same_v<Grade, ::fixy::atom::borrow>;

// What a binding holds in place of a seal when its payload does not copy as
// bytes, because then the binding does not copy as bytes either.
struct payload_is_no_bytes final {};

}  // namespace detail::usage

template <class Type, class... Atoms>
class[[= ::foundation::lifetime::no_start_over_bytes{}]] fn {
    // Tier 0 comes first because the compiler processes the class body
    // in order, so this message reaches the reader before any later
    // tier can fire on the sentinel type.
    static constexpr bool tier0_not_ctad_sentinel_ = !std::is_same_v<Type, detail::ctad::fn_ctad_blocked_use_mint_fn>;
    static_assert(tier0_not_ctad_sentinel_,
                  "fixy::fn<Type, Atoms...> [tier 0]: class template argument deduction "
                  "(`fixy::fn{value}`) is not supported.  Every value-carrying fn is born "
                  "through a mint factory, so one grep for \"mint_\" finds every binding.  "
                  "Use fixy::mint_fn<Type, Atoms...>(value), or fixy::mint_fn_for<Role>(value) "
                  "for a role from fixy/Role.h.");

    // The tier that refuses this pack, computed once.  Exactly one
    // tier's assertion below fires, because the walk returns the FIRST
    // failure and stops: asking a later tier's question about a pack an
    // earlier one refused is not merely redundant, it is a hard error
    // from inside the walks.  fixy/Reject.h carries that reasoning.
    static constexpr detail::reject::Tier refused_at_ = detail::reject::first_failing_tier_<Type, Atoms...>();

    static constexpr bool tier1_payload_ok_ = refused_at_ != detail::reject::Tier::Payload;
    static_assert(tier1_payload_ok_, "fixy::fn<Type, Atoms...> [tier 1]: Type must be a non-array, "
                                     "non-reference, non-function, cv-unqualified object type, because "
                                     "the binding holds it by value.  fixy::unholdable_payload<Type> "
                                     "names the offending type.");

    // Each message below is built only for a pack that its tier refuses.
    //
    // The message names the first entry that is not an atom and, for an
    // entry with the shape of an atom, the read that refuses it.
    static constexpr bool tier2_atoms_ok_ = refused_at_ != detail::reject::Tier::Malformed;
    static_assert(tier2_atoms_ok_,
                  ::foundation::core::message_on_refusal(tier2_atoms_ok_, ^^detail::reject::tier2_message_,
                                                         {^^Atoms...}));

    // There is no tier 3.  An unmentioned axis is not an error.

    // The message names the axis the pack graded twice, by name.
    static constexpr bool tier4_unique_ok_ = refused_at_ != detail::reject::Tier::Duplicate;
    static_assert(tier4_unique_ok_,
                  ::foundation::core::message_on_refusal(tier4_unique_ok_, ^^detail::reject::tier4_message_,
                                                         {^^Atoms...}));

    // The message names the corpus entry that refused the pack with its
    // citation, the collision rules that refused it by code, or both.
    static constexpr bool tier5_composition_ok_ = refused_at_ != detail::reject::Tier::Composition;
    static_assert(tier5_composition_ok_,
                  ::foundation::core::message_on_refusal(tier5_composition_ok_, ^^detail::reject::tier5_message_,
                                                         {^^Type, ^^Atoms...}));

    // Naming the tag puts its class name into the compiler's
    // instantiation trail, beside the message above.  A passing pack
    // selects void, which names nothing and stays silent.  One alias
    // rather than one per tier, because only one tier ever fires.
    using refused_tag_ = [:detail::reject::tier_tag_<Type, Atoms...>():];

    // A payload tier 1 refused is replaced by a stand-in below, because
    // a member's type is instantiated with the class whatever the
    // assertion above concluded: `const void&` and a `void` parameter
    // are hard errors that buried the tier-1 message under six more.
    // For every payload tier 1 admits, held_ IS Type, so nothing about
    // a well-formed binding changes.
    using held_ = std::conditional_t<IsAcceptedPayload<Type>, Type, int>;

public:
    using value_type = Type;

    // The grade on one axis.  This is the whole resolver surface: there
    // are no resolve_usage_t, resolve_effect_t and seventeen siblings,
    // because every axis is asked the same question the same way.
    template <Axis A>
    using grade_on = [:detail::resolve::grade_<A, Type, Atoms...>():];

    // Whether the pack says anything about an axis.  A reader asking
    // "is this binding deliberate here, or did it take the default?"
    // gets an answer, which the silent-default design would otherwise
    // hide.  The answer is the one answer of fixy/Collision.h, which the
    // collision rules and the grade lookup read too.
    template <Axis A>
    static constexpr bool mentions_axis = ::fixy::collision::detail::names_axis_(
        ::fixy::collision::detail::record_of_(
            ::fixy::collision::detail::pack_record_cell_v<::fixy::collision::pack_key<Atoms...>>,
            ^^::fixy::collision::pack_key<Atoms...>),
        A);

    static constexpr std::size_t atom_count = sizeof...(Atoms);

private:
    // A pack that a tier refuses stops at the assertion of that tier, so
    // its binding keeps the copies of its payload, and no second error
    // buries the message of the tier.
    [[nodiscard]] static consteval bool admits_copy_() noexcept {
        if constexpr (refused_at_ != detail::reject::Tier::Ok) {
            return true;
        } else {
            return detail::usage::admits_copy_v<grade_on<Axis::Usage>>;
        }
    }

public:
    // The Usage grade decides the copies of the binding.  The strict pole
    // of the axis is the linear grade, so fn<int> uses its value exactly
    // one time and has no copy, although int copies.  The affine grade and
    // the grade of a capability give no copy either.  The grades copy,
    // ghost and borrow keep the copies of the payload.  A move stays, and
    // a payload that does not copy gives a binding that does not copy.
    static constexpr bool admits_copy = admits_copy_();

private:
    // A default binding holds Type{}, and no mint admitted that value.  A
    // pack that names no atom takes the strict pole on each axis: it states
    // no fact about the value and grants no right over it, so its default
    // binding claims nothing.  Each atom states a fact, such as the
    // predicate of refined_with, or grants a right, such as atom::copy, and
    // Type{} need not hold that fact.  A pack that a tier refuses keeps the
    // default constructor, as it keeps its copies, so no second error
    // buries the message of the tier.
    [[nodiscard]] static consteval bool admits_default_() noexcept {
        return sizeof...(Atoms) == 0 || refused_at_ != detail::reject::Tier::Ok;
    }

public:
    static constexpr bool admits_default = admits_default_();

    // The default constructor of the empty pack stays public, so an fn can
    // be a member of an aggregate that default-initializes.
    constexpr fn()
        requires admits_default
    = default;
    fn()
        requires(!admits_default)
    = delete("a binding that names an atom states a fact about its value or grants a right over it, and a default "
             "binding would hold Type{}, which no mint admitted: mint the binding with fixy::mint_fn");

    // Each special member follows the payload too, so a defaulted member
    // never stands for a member that the payload does not have.
    constexpr fn(fn const&)
        requires(admits_copy && std::is_copy_constructible_v<held_>)
    = default;
    fn(fn const&)
        requires(!admits_copy)
    = delete("the Usage grade of this binding uses its value at most one time, so the binding has no copy: move "
             "it, or state the grade atom::copy");
    constexpr fn& operator=(fn const&)
        requires(admits_copy && std::is_copy_assignable_v<held_>)
    = default;
    fn& operator=(fn const&)
        requires(!admits_copy)
    = delete("the Usage grade of this binding uses its value at most one time, so the binding has no copy: move "
             "it, or state the grade atom::copy");
    constexpr fn(fn&&)
        requires std::is_move_constructible_v<held_>
    = default;
    constexpr fn& operator=(fn&&)
        requires std::is_move_assignable_v<held_>
    = default;

    // The accessors read and consume; none of them hands out a mutable
    // lvalue reference.  An accessor that returns Type& for a non-const
    // lvalue would reopen the door the private constructor closes:
    // `binding.value() = x` would put any value under the pack of the
    // binding without naming a mint.  Consuming through the rvalue
    // overload still moves the payload out, which is the only mutation a
    // binding's own discipline permits.
    [[nodiscard]] constexpr const held_& value() const& noexcept { return value_; }
    [[nodiscard]] constexpr held_&& value() && noexcept { return std::move(value_); }

private:
    // Wrapping a value is an authorization event: the caller asserts
    // that this value belongs under this pack.  Keeping the value
    // constructor private and befriending only the mint factories
    // leaves one name to grep for to find every such event.
    //
    // The Refinement grade is a fact about the value.  The mint of a pack
    // that states refined_with<Pred> takes a Refined of that predicate
    // (fixy/Refined.h), so the type of its argument carries the fact, and
    // the constructor runs no check.  Tier 5 of fixy/Reject.h makes sure
    // that a call of the predicate can run on the payload.
    explicit constexpr fn(held_ v) noexcept(std::is_nothrow_move_constructible_v<held_>) : value_{std::move(v)} {}

    template <class T, class... G>
        requires IsUnrefinedBinding<T, G...>
    friend constexpr auto mint_fn(T) noexcept(std::is_nothrow_move_constructible_v<T>) -> fn<T, G...>;

    // The refined mints take the proof as a deduced Proof, so no friend of
    // this class names Refined.  A gate that reads this class then reads no
    // definition of Refinement and no comparison of it.
    template <class T, class... G, class Proof>
        requires IsRefinedProofOf<Proof, T, G...>
    friend constexpr auto mint_fn(Proof) noexcept(std::is_nothrow_move_constructible_v<T>) -> fn<T, G...>;

    template <template <class> class Role, class T>
        requires IsUnrefinedRoleFor<Role, T>
    friend constexpr auto mint_fn_for(T) noexcept(std::is_nothrow_move_constructible_v<T>) -> Role<T>;

    template <template <class> class Role, class Proof>
        requires IsRefinedProofForRole<Role, Proof>
    friend constexpr auto
        mint_fn_for(Proof) noexcept(std::is_nothrow_move_constructible_v<detail::refinement::proved_payload_t<Proof>>)
            -> Role<detail::refinement::proved_payload_t<Proof>>;

    // Bytes hold a payload and none of the facts that a mint asks for, so no
    // byte route builds a binding.  The annotation of the class refuses the
    // doors of the base, and the seal refuses std::bit_cast.  A payload that
    // does not copy as bytes refuses it for the binding too.  A seal beside
    // such a payload would add nothing, and next to a second seal inside the
    // payload it would need a byte of its own (foundation/ByteSeal.h).
    using seal_type_ = std::conditional_t<std::is_trivially_copyable_v<held_>, ::foundation::lifetime::byte_seal,
                                          detail::usage::payload_is_no_bytes>;

    held_ value_{};
    [[no_unique_address]] seal_type_ seal_{};
};

template <class T>
fn(T) -> fn<detail::ctad::fn_ctad_blocked_use_mint_fn>;

// ---------------------------------------------------------------------
// The doors.  The requires-clause repeats what the class body asserts.
// It earns its place by putting the gate in the signature, where a
// reader of the declaration sees it and where a failed call reports at
// the call site rather than inside the instantiation.
//
// A pack that states refined_with<Pred> takes a Refined<Pred, Type>, and
// each other pack takes the payload.  A refined pack refuses a plain
// payload, so no binding claims a fact that no check made.

template <class Type, class... Atoms>
    requires IsUnrefinedBinding<Type, Atoms...>
[[nodiscard]] constexpr auto mint_fn(Type v) noexcept(std::is_nothrow_move_constructible_v<Type>)
    -> fn<Type, Atoms...> {
    return fn<Type, Atoms...>{std::move(v)};
}

template <class Type, class... Atoms, class Proof>
    requires IsRefinedProofOf<Proof, Type, Atoms...>
[[nodiscard]] constexpr auto mint_fn(Proof proof) noexcept(std::is_nothrow_move_constructible_v<Type>)
    -> fn<Type, Atoms...> {
    return fn<Type, Atoms...>{detail::refinement::take_proved_(std::move(proof))};
}

template <template <class> class Role, class Type>
    requires IsUnrefinedRoleFor<Role, Type>
[[nodiscard]] constexpr auto mint_fn_for(Type v) noexcept(std::is_nothrow_move_constructible_v<Type>) -> Role<Type> {
    return Role<Type>{std::move(v)};
}

template <template <class> class Role, class Proof>
    requires IsRefinedProofForRole<Role, Proof>
[[nodiscard]] constexpr auto
mint_fn_for(Proof proof) noexcept(std::is_nothrow_move_constructible_v<detail::refinement::proved_payload_t<Proof>>)
    -> Role<detail::refinement::proved_payload_t<Proof>> {
    return Role<detail::refinement::proved_payload_t<Proof>>{detail::refinement::take_proved_(std::move(proof))};
}

// ---------------------------------------------------------------------
// The row a binding requires of its caller's context.
//
// A binding declares its effects in two places: the grade on
// Axis::Effect, and the lift of each atom that reaches a real operation.
// A futex call, a park and a system call each lift the row of the
// operation they name.  The row a binding requires is the union of the
// two.  The concept below is the gate a caller writes, so a caller does
// not write the row a second time by hand.
//
// The work is in fixy/Atom.h.  Its closed relation answers for both
// shapes the grade can take, the stated `with<Es...>` and the bare Row
// the strict pole leaves behind, and binding_row_of_t joins that row
// with the lifts of the pack.  A grade of any other shape fails there,
// with its own name in the diagnostic.  The collision rules and the
// corpus read the same join, so the gate and the rules cannot disagree
// about what a binding does.
//
// Why the lifts are part of the row.  A binding can state a futex call,
// `fn<int, syscall::per<SyscallId::futex>>`, and leave its Effect grade
// at the strict pole.  A row read from the grade alone is then the empty
// row, and the empty row is a Subrow of the row of every context.  A
// context that admits nothing then admits a call that can park the
// caller.
//
// The federation key does not read this row.  It folds the grade on each
// axis, and a lift is not a grade, so a lift cannot move the key of a
// binding.
namespace detail::binding_row {

template <class F>
struct of_;

template <class Type, class... Atoms>
struct of_<fn<Type, Atoms...>> {
    using type = atom::binding_row_of_t<typename fn<Type, Atoms...>::template grade_on<Axis::Effect>, Atoms...>;
};

}  // namespace detail::binding_row

template <class F>
    requires is_fn_v<F>
using binding_row_t = typename detail::binding_row::of_<std::remove_cvref_t<F>>::type;

// A context admits a binding when it admits every effect the binding
// declared.  Both halves are checked: a first argument that is not a
// context fails here rather than being read as one.
template <class Ctx, class F>
concept CtxAdmitsBinding =
    ::foundation::effects::IsCtx<Ctx> && is_fn_v<F> && ::foundation::effects::CtxAdmits<Ctx, binding_row_t<F>>;

// ---------------------------------------------------------------------
// The federation cache key of a binding.
//
// A cache key pairs a content hash with a row hash.  The content hash
// says which computation; the row hash says under which discipline.  A
// binding is exactly a discipline over a payload, so the row hash is the
// only half of the key that can tell two bindings over one payload apart.
//
// Without a specialisation here a binding reaches the primary template in
// foundation/diag/RowHash.h, which answers zero.  Zero is the right
// answer for a payload carrying no row and the wrong answer for a
// binding: every binding in the tree would share one slot, and a kernel
// compiled for a pure copy would be served to a caller that performs IO
// and emits publicly.  That is a soundness failure rather than a cache
// inefficiency, because the two disciplines are not interchangeable.
//
// The fold cannot be the graded one.  That fold reads a single modality,
// a single lattice and a payload, which is what a one-axis carrier
// publishes; a binding publishes a grade per axis and is the resolver
// across them, so it has no singular lattice and no singular modality to
// offer.  It folds its own axes instead.
//
// The roster is derived from the Axis enum rather than listed, so an axis
// added to the table folds in without an edit here.  A listed roster can
// lose an axis, and an axis outside the list cannot reach the key at
// all.
//
// Three shapes of grade fold three ways.
//
// The Type axis carries the payload, which may itself be a row-bearing
// wrapper stack, so it recurses through the same contribution.  A bare
// payload contributes zero there and the remaining axes carry the
// discrimination, which is deliberate: payload identity belongs to the
// content hash, the other half of the key.
//
// The Effect axis folds through the row rather than through the grade's
// type, and that is what makes the key a function of the effect SET.  A
// row is a set of atoms, `with<Bg, Alloc>` and `with<Alloc, Bg>` are
// distinct types naming one set, and the row specialisation sorts and
// dedups.  Reading the grade's type instead would give those two spellings
// two slots for one discipline.  It also collapses the axis's two legal
// grade shapes onto one answer, the stated `with<Es...>` and the bare row
// its strict pole leaves behind, which is what fixy/Atom.h already
// promises about them: an empty stated pack and the strict pole mean the
// same thing.
//
// The Effect axis is a Row axis, and so is the Observability axis.  A Row
// axis takes the union of its atoms, and its grade is the atom over the
// union.  So two packs that state one set of effects on a Row axis fold one
// set, in the order of the bits of the row, whatever atoms each pack wrote.
// The Observability axis folds the canonical identity of the surface over
// its row, in the order of the bits of the row, and not the row hash.  B001
// refuses a pack that names the axis with an empty surface where the pole
// passes, so the empty surface and the pole keep two slots.
//
// Every other axis folds the canonical identity of its resolved grade,
// which it reads through foundation/diag/RowHash.h's
// lattice_canonical_id.  That function defaults to the reflected identity,
// and the reflected identity is the only canonical identity an atom
// publishes — an atom carries no meaning beyond the axis it engages, by
// fixy/Atom.h's own words.  It also discriminates a parametric atom by
// its argument, so a declassification under one policy takes a different
// slot from the same declassification under another.
//
// The indirection is what lets one axis hold two grade spellings for one
// claim.  An atom that names a level, and the strict pole at that same
// level, are distinct types.  A fold that reads the reflected identity
// directly therefore gives one claim two slots.  The Effect axis never
// had that problem, because the branch above folds through the row and
// the row already collapses a stated empty pack onto the strict pole.
// Every other axis closes it one statement at a time: an atom states in
// its own definition that it takes the identity of the pole, with a
// canonical_identity member (fixy/Atom.h).
//
// Each statement is one judgment, and the judgment is made against
// the code rather than against the naming.  The direction of the two
// errors is not symmetric.  Two spellings left apart cost a cache miss
// and a recompile.  Two spellings merged without an equivalence behind
// them serve a kernel compiled under one discipline to a caller under
// another, which is the direction this key must never move.  So a
// statement is owed a consumer that already treats the two
// spellings alike, and the Security and Trust axes show that the naming
// alone does not tell: the two read the same way and decide opposite
// ways.  The cells at the foot of test/fixy/test_row_hash_wrappers.cpp
// hold both answers, with the consumer that establishes each.
//
// What does not fold in is whether the pack MENTIONED an axis.  Two
// bindings whose resolved grades agree make the same claim, and whether
// one wrote the atom out is a diagnostic distinction rather than an
// identity one.  Folding it would split one discipline across two slots.
//
// The combiner is order-sensitive, so the walk is in enumerator order and
// nothing sorts it.  That order is the enum's, which is append-only.  A new
// axis still moves every key: the walk folds one more step for it into
// every binding, the strict pole included, so each B and S entry of the
// foundation golden changes.  Appending keeps the old axes at their fold
// positions, so a renumbering is worse, but neither leaves a key in place.
// A new point on an existing axis moves only the keys of bindings that
// spell it.
//
// Portability is the bound foundation/diag/RowHash.h sets out. A grade's
// identity comes from a reflected name, so these keys agree only among
// peers on one toolchain, and peers that are not must key through
// federation_key_with_toolchain of fixy/FederatedNumbers.h.

namespace detail::row_hash {

// An expansion statement redeclares its variable per expansion and each
// declaration shadows the one before, the same shape the resolver above
// suppresses for the same reason.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"

template <class Binding>
[[nodiscard]] consteval std::uint64_t fold_axes_() noexcept {
    std::uint64_t h = ::foundation::diag::detail::WRAPPER_MULTI_AXIS_BINDING_TAG;
    // The range is materialised into a static array because the
    // reflection query returns a vector, whose allocation is not a
    // constant in the context an expansion statement needs.
    static constexpr ::foundation::reflect::ReflectionList axis_members =
        ::foundation::reflect::reflection_list<^^Binding>(std::meta::enumerators_of(^^Axis));
    template for (constexpr auto axis_member : axis_members) {
        constexpr Axis axis = [:axis_member:];
        using Grade = typename Binding::template grade_on<axis>;
        if constexpr (axis == Axis::Type) {
            h = ::foundation::diag::detail::combine_ids(h, ::foundation::diag::row_hash_contribution_v<Grade>);
        } else if constexpr (axis == Axis::Effect) {
            h = ::foundation::diag::detail::combine_ids(
                h, ::foundation::diag::row_hash_contribution_v<atom::effect_row_of_t<Grade>>);
        } else if constexpr (axis == Axis::Observability && Binding::template mentions_axis<axis>) {
            constexpr std::meta::info canonical = ::fixy::collision::canonical_surface_of(^^Grade);
            using Canonical = [:canonical:];
            h = ::foundation::diag::detail::combine_ids(
                h, ::foundation::diag::read_canonical_id(::foundation::diag::canonical_id_cell_of<Canonical>,
                                                         ^^Canonical));
        } else {
            h = ::foundation::diag::detail::combine_ids(
                h, ::foundation::diag::read_canonical_id(::foundation::diag::canonical_id_cell_of<Grade>, ^^Grade));
        }
    }
    return h;
}

#pragma GCC diagnostic pop

}  // namespace detail::row_hash

}  // namespace fixy

// The specialisation lives on this side of the layer boundary because
// foundation may name only foundation and the standard library, while
// fixy may name foundation.  A binding is a fixy type, so the only place
// the two layers can meet is here.
namespace foundation::diag {

template <class Type, class... Atoms>
struct row_hash_contribution<::fixy::fn<Type, Atoms...>> {
    static constexpr std::uint64_t value = ::fixy::detail::row_hash::fold_axes_<::fixy::fn<Type, Atoms...>>();
};

}  // namespace foundation::diag
