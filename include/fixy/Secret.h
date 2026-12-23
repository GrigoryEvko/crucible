#pragma once

// A classified value cannot silently duplicate, so copy is deleted and
// a move is the only transfer.  Deriving a new value keeps the
// classification, and the single exit is a named declassification
// whose policy tag is the audit trail.
//
// The two doors are mint_secret<T>(args...) and mint_secret_from_call(make).
// The first builds the payload from arguments.  The second builds the
// payload in its place as the prvalue of a call, so no argument holds a
// copy of it.  A linear payload, such as a Linear<T>, takes the second
// door: the first reads its arguments through a closure that captures them
// by reference, and the rule linear-capture refuses such a capture of a
// linear object.  Classification is
// deliberately open to enter and audited to leave: declassification is
// the only way to get the value back out, deriving keeps the
// classification, and zeroizing destroys it.  That asymmetry, not the
// factory, is the actual guarantee; the factory exists so a named site
// can be searched for.
//
// The policy tags live in fixy/Tags.h.  The fail-closed namespace below
// is the roster of the admitted policies, and the assertions derived
// from it check that the roster is complete.

#include <fixy/GradedFacade.h>
#include <fixy/Tags.h>
#include <foundation/Lifetime.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/algebra/Graded.h>
#include <foundation/algebra/lattices/ConfLattice.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Zeroize.h>
#include <foundation/diag/FailClosed.h>
#include <foundation/reflect/Instance.h>
#include <foundation/reflect/TypeComponents.h>

#include <compare>
#include <concepts>
#include <cstddef>
#include <meta>
#include <type_traits>
#include <utility>

// Searching for a declassification by its policy tag only enumerates
// every escape from classification if the policy universe is closed.
// The marker base in fixy/Tags.h closes the set of tags; the namespace
// below closes the set of tags a value can leave through.  A tag that
// derives from the base and has no edge here is declared and not
// admitted, and declassify<Tag>() rejects it.
//
// Every edge starts at `classified`, the lattice position a Secret
// occupies (Secret<T>::lattice_type, pinned in the class body).  The
// From end is the wrapper's own grade rather than an ad-hoc marker so
// that the edge reads as "out of the Secret tier, through this
// channel", and a wrapper at another confidentiality tier cannot
// borrow these edges.
namespace fixy::tags::secret_policy::admitted_policies {

using classified = ::foundation::algebra::lattices::conf::SecretTier;

inline constexpr ::foundation::fail_closed::edge<classified, AuditedLogging> audited_logging{};
inline constexpr ::foundation::fail_closed::edge<classified, WireSerialize> wire_serialize{};
inline constexpr ::foundation::fail_closed::edge<classified, HashForCompare> hash_for_compare{};
inline constexpr ::foundation::fail_closed::edge<classified, LengthOnly> length_only{};
inline constexpr ::foundation::fail_closed::edge<classified, UserDisplay> user_display{};
inline constexpr ::foundation::fail_closed::edge<classified, AuthorizedReplay> authorized_replay{};

// Every read counts the members against this seal, so a member that
// another file adds stops the build rather than admitting a new exit
// from the Secret tier.  The count is the six edges and `classified`.
inline constexpr ::foundation::fail_closed::seal sealed{.members = 7};

}  // namespace fixy::tags::secret_policy::admitted_policies

namespace fixy {

// This is what makes the audit trail structural rather than a
// convention: an ad-hoc struct is rejected, so every declassification
// must name a tag from the closed set in fixy/Tags.h.
template <typename Policy>
concept DeclassificationPolicy =
    std::is_class_v<Policy> && std::derived_from<Policy, tags::secret_policy::secret_policy_base>;

// A policy leaves classification only along its edge.
template <typename Policy>
concept AdmittedDeclassification =
    DeclassificationPolicy<Policy>
    && ::foundation::fail_closed::Admitted<^^tags::secret_policy::admitted_policies,
                                           tags::secret_policy::admitted_policies::classified, Policy>;

// The length of a classified container is classified too.  A length can
// tell one kind of key from another, or give the number of records in a
// set.  So the LengthOnly policy is the one exit for a length, and that
// policy releases the length and never the payload.  Each other admitted
// policy releases the payload.  A search for
// `declassify<secret_policy::LengthOnly>` finds each release of a length.
template <typename Policy>
concept LengthDeclassification =
    AdmittedDeclassification<Policy> && std::same_as<Policy, tags::secret_policy::LengthOnly>;

template <typename Policy>
concept PayloadDeclassification = AdmittedDeclassification<Policy> && !LengthDeclassification<Policy>;

// The rules transform() places on its callable.  Each is its own
// concept, so a refusal names the rule that was broken instead of the
// bare fact that constraints were not satisfied.  The fifth rule, no
// linear value by value, is HoldsNoLinearValue of foundation/Linear.h.
//
// A reference return would alias the payload.  The storage is moved
// from by the time the caller reads the alias, and the alias carries
// no policy tag, which is the one thing declassify<Policy>() exists to
// require.  A void return has nothing to rewrap.  The likely intent is
// an observation of the payload, and an observation also belongs
// behind a policy.
template <typename F, typename T>
concept TransformReturnsByValue = !std::is_reference_v<::foundation::linear::lent_result_t<F, T&&>>;

template <typename F, typename T>
concept TransformReturnsNonVoid = !std::is_void_v<::foundation::linear::lent_result_t<F, T&&>>;

namespace detail {

// True when the call of F takes its one parameter by reference to T.
// Reflection reads the parameter, as the rvalue match of
// foundation/core/Choice.h reads the parameter of an arm.  A reference to a
// different type binds to a temporary that a conversion builds from the
// payload, which is a copy too, so the referred type must be T.  A callable
// whose parameter reflection cannot read gives false, so the rule fails
// closed.
template <typename F, typename T>
[[nodiscard]] consteval bool transform_takes_payload_by_reference_() {
    std::meta::info const parameter = ::foundation::core::detail::arm_parameter_of_<F, T>();
    return parameter != std::meta::info{} && std::meta::is_reference_type(parameter)
        && std::meta::dealias(std::meta::remove_cvref(parameter)) == std::meta::dealias(^^T);
}

}  // namespace detail

// A parameter by value is a copy of the payload, and so is a reference to a
// different type, and nothing zeroizes that copy at the end of the call.  So
// the callable takes the payload by reference to T, as T const& or T&&.
template <typename F, typename T>
concept TransformTakesPayloadByReference = detail::transform_takes_payload_by_reference_<F, T>();

namespace detail {

// The depth to which the walk of a callable reads the objects that it
// reaches.  A walk that gets to the depth counts as one that writes, so the
// rule fails closed, also on a type that reaches itself through a pointer.
inline constexpr int transform_walk_depth = 8;

[[nodiscard]] consteval bool reaches_writable_object_(std::meta::info type, int depth);

// True when a part of a class can write an object outside the class: a
// reference to an object that is not const, a member declared mutable, or a
// part that reaches such an object.
[[nodiscard]] consteval bool part_reaches_writable_object_(::foundation::reflect::TypeNode const& part, int depth) {
    if (part.is_mutable) return true;
    if (part.was_reference && !part.was_const) return true;
    return reaches_writable_object_(part.type, depth - 1);
}

// True when a value of the type can write an object outside its own bytes:
// it holds a pointer to an object that is not const, or a class part that
// can, also behind a reference or a pointer to const.  A class whose state the
// walk cannot read counts as one that writes.  The walk reads the captures of
// a closure through member_components_of of foundation/reflect/TypeComponents.h.
// Complexity: linear in the parts that the walk reaches, to
// transform_walk_depth levels.
[[nodiscard]] consteval bool reaches_writable_object_(std::meta::info type, int depth) {
    if (depth <= 0) return true;
    std::meta::info const bare = std::meta::dealias(std::meta::remove_cv(type));
    if (std::meta::is_pointer_type(bare)) {
        std::meta::info const pointee = std::meta::remove_pointer(bare);
        if (std::meta::is_function_type(pointee)) return false;
        if (!std::meta::is_const_type(pointee)) return true;
        return reaches_writable_object_(pointee, depth - 1);
    }
    if (std::meta::is_array_type(bare)) return reaches_writable_object_(std::meta::remove_all_extents(bare), depth);
    if (!std::meta::is_class_type(bare) && !std::meta::is_union_type(bare)) return false;
    if (!std::meta::is_complete_type(bare)) return true;
    ::foundation::reflect::TypeNode const root{bare, true};
    if (::foundation::reflect::holds_unreadable_state(root)) return true;
    for (::foundation::reflect::TypeNode const& part : ::foundation::reflect::member_components_of(root)) {
        if (part_reaches_writable_object_(part, depth)) return true;
    }
    return false;
}

}  // namespace detail

// The callable holds no reference and no pointer through which it writes an
// object outside it, by a capture or by a member.  Such a callable could put
// the payload, or a value derived from it, in that object, and the value
// would leave classification with no declassify<Policy>() and no audit
// entry.  A callable reads an input of the caller through a capture by value
// or by reference to const, and it gives each result as its return value,
// which the derived Secret holds.  A write to an object of static storage is
// out of reach of the rule: no capture and no member names it.
template <typename F>
concept TransformWritesNoOuterObject =
    !detail::reaches_writable_object_(^^std::remove_cvref_t<F>, detail::transform_walk_depth);

// The callable also holds no linear value by value, because transform calls
// it and a call is no consume.
template <typename F, typename T>
concept SecretTransformer = ::foundation::linear::LentCall<F, T&&> && ::foundation::linear::HoldsNoLinearValue<F>
                         && TransformReturnsByValue<F, T> && TransformReturnsNonVoid<F, T>
                         && TransformTakesPayloadByReference<F, T> && TransformWritesNoOuterObject<F>;

// The rules of derive() on its callable, which reads the payload by
// reference to const: the rules of transform() over T const&.  The callable
// also holds no linear value by value, because derive calls it and a call is
// no consume.
template <typename F, typename T>
concept SecretDeriver =
    ::foundation::linear::LentCall<F, T const&>
    && !std::is_reference_v<::foundation::linear::lent_result_t<F, T const&>>
    && !std::is_void_v<::foundation::linear::lent_result_t<F, T const&>> && TransformTakesPayloadByReference<F, T>
    && TransformWritesNoOuterObject<F> && ::foundation::linear::HoldsNoLinearValue<F>;

// A payload that a Secret can hold: a value that the Secret clears after a
// move from it and at its end (ClearsOnEnd of foundation/core/Zeroize.h).  A
// trivially copyable payload clears with zeroize_bytes.  A payload of another kind
// states a clear door, as the mTLS private key and a Linear of a trivially
// copyable value do.  A payload that the Secret could not clear would leave
// the bytes of a secret in a dead object, so it does not compile.
template <typename T>
concept SecretPayload = ::foundation::core::ClearsOnEnd<T>;

template <typename T>
    requires SecretPayload<T>
class Secret;

// The constructors are private, so this is the door.
template <typename T, typename... Args>
    requires SecretPayload<T> && std::is_constructible_v<T, Args...>
[[nodiscard]] constexpr Secret<T> mint_secret(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>);

// A call that builds the payload of a Secret: an object that moves with no
// throw, and that the mint calls one time as an rvalue, with no argument
// and no throw.  The call gives a prvalue of an object type with no cv
// qualifier, which becomes the payload in its place.  A call that gives a
// reference would copy an object that stays outside the Secret.  The call
// holds no linear value by value, because the mint calls it and a call is no
// consume: a linear payload is built in the call, as mint_linear does.
template <typename Make>
concept SecretPayloadCall =
    std::is_object_v<Make> && !std::is_const_v<Make> && ::foundation::linear::HoldsNoLinearValue<Make>
    && std::is_nothrow_move_constructible_v<Make> && ::foundation::linear::LentNothrowCall<Make&&>
    && std::is_object_v<::foundation::linear::lent_result_t<Make&&>>
    && std::same_as<::foundation::linear::lent_result_t<Make&&>,
                    std::remove_cv_t<::foundation::linear::lent_result_t<Make&&>>>
    && SecretPayload<::foundation::linear::lent_result_t<Make&&>>;

template <SecretPayloadCall Make>
[[nodiscard]] constexpr Secret<::foundation::linear::lent_result_t<Make&&>> mint_secret_from_call(Make make) noexcept;

// A call that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).  The
// overload tests no call, as the twin of call_lent does.
template <typename Make>
    requires std::is_object_v<Make> && ::foundation::core::LinearBody<Make>
void mint_secret_from_call(Make make) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// The annotation secret_payload of foundation/core/Zeroize.h tells each typed
// release door of the base that a block of a Secret, or of a type that holds
// one, holds a secret, so the door clears the block before it goes back.
template <typename T>
    requires SecretPayload<T>
class [[nodiscard]][[= ::foundation::core::secret_payload{}]] Secret
    : public graded_facade<
          ::foundation::algebra::ModalityKind::Comonad,
          ::foundation::algebra::lattices::ConfLattice::At<::foundation::algebra::lattices::Conf::Secret>, T> {
public:
    // value_type, modality and the two name forwarders arrive from
    // graded_facade.  The base is dependent, so the two names this
    // class body uses unqualified are re-declared here rather than
    // found by lookup.
    using facade_ =
        graded_facade<::foundation::algebra::ModalityKind::Comonad,
                      ::foundation::algebra::lattices::ConfLattice::At<::foundation::algebra::lattices::Conf::Secret>,
                      T>;
    using typename facade_::graded_type;
    using typename facade_::lattice_type;

    static_assert(std::is_same_v<lattice_type, tags::secret_policy::admitted_policies::classified>,
                  "The From end of every admitted_policies edge must be the lattice position "
                  "Secret<T> occupies, or declassify<Policy>() consults edges out of a tier "
                  "this wrapper does not sit at.");

private:
    graded_type impl_;
    // No byte route builds a Secret, so no byte route reads a classified
    // value out with no declassify<Policy>() and no audit entry.
    // std::bit_cast refuses the class, and -Wclass-memaccess refuses a
    // memcpy.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    using key_ = ::foundation::algebra::grade_key<Secret>;

    // The payload in its place, for transform.  A storage door: transform runs
    // on a Secret that its caller gives up, so the callable can take a linear
    // payload out of it.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr T& own_payload_() noexcept {
        return impl_.peek_mut(key_{});
    }

    // Clears the payload of its Secret at the end of its scope, after the
    // return of transform has built the derived Secret.
    struct ZeroizeAtEnd_ {
        Secret& source;

        constexpr ~ZeroizeAtEnd_() { source.zeroize(); }
    };

    // Each constructor builds the payload in its place in the Graded, from
    // the prvalue of a call.  A constructor that took the payload by value
    // would leave a copy of the secret bytes in its parameter, and in the
    // parameter of the Graded, and nothing would clear either copy.
    template <typename Make>
        requires ::foundation::linear::LentCall<Make&&> && std::same_as<::foundation::linear::lent_result_t<Make&&>, T>
    constexpr Secret(::foundation::algebra::graded_from_call_t,
                     Make&& make) noexcept(::foundation::linear::LentNothrowCall<Make&&>)
        // The lent check reads no byte of make, and it comes before the move.
        : impl_{key_{}, ::foundation::algebra::graded_from_call,
                (::foundation::linear::lend_kept(make), static_cast<Make&&>(make)),
                typename lattice_type::element_type{}} {}

    template <typename... Args>
        requires std::is_constructible_v<T, Args...>
    constexpr explicit Secret(std::in_place_t, Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>)
        : impl_{key_{}, ::foundation::algebra::graded_from_call,
                [&args...]() noexcept(std::is_nothrow_constructible_v<T, Args...>) {
                    return T(std::forward<Args>(args)...);
                },
                typename lattice_type::element_type{}} {}

    template <typename U, typename... Args>
        requires SecretPayload<U> && std::is_constructible_v<U, Args...>
    friend constexpr Secret<U> mint_secret(Args&&... args) noexcept(std::is_nothrow_constructible_v<U, Args...>);

    template <SecretPayloadCall Make>
    friend constexpr Secret<::foundation::linear::lent_result_t<Make&&>> mint_secret_from_call(Make make) noexcept;

    // transform() derives a Secret<R> from a Secret<T>, so each
    // specialization constructs its siblings.
    template <typename U>
        requires SecretPayload<U>
    friend class Secret;

public:
    Secret(const Secret&) = delete("Secret<T> cannot be silently duplicated");
    Secret& operator=(const Secret&) = delete("Secret<T> cannot be silently duplicated");

    // A move gives the payload to the target and zeroizes the source, and
    // the end of a Secret zeroizes its payload.  So no dead Secret keeps a
    // byte of a classified value.  A self-move keeps the payload.
    constexpr Secret(Secret&& other) noexcept : impl_{std::move(other.impl_)} { other.zeroize(); }
    constexpr Secret& operator=(Secret&& other) noexcept
        requires std::is_move_assignable_v<T>
    {
        if (this != &other) {
            impl_ = std::move(other.impl_);
            other.zeroize();
        }
        return *this;
    }
    constexpr ~Secret() { zeroize(); }

    // A classified value cannot steer a branch, an address or an order.
    // Each of these turns the value into timing or into a memory access
    // pattern, which is the leak that fixy::ct exists to prevent.  The
    // operators are deleted, not absent, so a refusal gives its reason
    // and a requires-expression reads false.
    //
    // operator bool takes the branch condition and the copy to bool.  The
    // integral template takes an index, an offset added to a pointer and
    // any other integer use: a subscript or a pointer sum converts its
    // operand to std::ptrdiff_t or std::size_t, and the template matches
    // that type exactly.  The comparison operators are hidden friends over
    // any second operand, so `secret == x`, `x == secret`, `secret < x`
    // and the rewritten forms all select them.
    //
    // Compare classified data with a fixy::ct primitive inside
    // transform().  The mask it returns stays classified until
    // declassify<HashForCompare>() releases it.
    operator bool() const = delete("[Secret_BranchCondition] a classified value cannot be a branch condition. "
                                   "Select with fixy::ct::select inside transform(), or release the value "
                                   "with declassify<Policy>() first.");

    template <std::integral I>
        requires(!std::same_as<I, bool>)
    operator I() const = delete("[Secret_IndexOrArithmetic] a classified value cannot become an integer, "
                                "an index or a pointer offset, because the address then depends on the "
                                "secret.  Derive with fixy::ct inside transform(), or release the value "
                                "with declassify<Policy>() first.");

    template <typename U>
    friend constexpr bool operator==(Secret const&, U const&) =
        delete("[Secret_Compare] a classified value cannot be compared with ==, because the compare "
               "exits early.  Compare with fixy::ct::eq inside transform(), and release the mask "
               "with declassify<HashForCompare>().");

    template <typename U>
    friend constexpr std::strong_ordering operator<=>(Secret const&, U const&) =
        delete("[Secret_Order] a classified value cannot be ordered with <, <=, >, >= or <=>.  "
               "Order with fixy::ct::less inside transform(), and release the mask with "
               "declassify<HashForCompare>().");

    // This is not a way out of classification: it derives a different
    // classified value from the original.  The callable holds no reference
    // and no pointer through which it writes an object outside it
    // (TransformWritesNoOuterObject), so its one output is its return value,
    // and the intended use is a transformation such as a decode or a hash
    // fold.
    //
    // The callable gets the payload in its place in this Secret, as an
    // rvalue reference, and it takes the payload by reference.  So the call
    // makes no copy of the bytes.  After the call, the Secret zeroizes its
    // payload, as the source of a move does.
    //
    // The rules on the callable are constraints, not assertions in the
    // body.  A callable that breaks one never reaches the trailing
    // return type, so Secret<T&> is never named, and a caller's
    // requires-expression reads false instead of stopping the build.
    // The two assertions below restate the rules for a reader of this
    // body, as declassify() does, and cannot fire.
    template <typename F>
        requires SecretTransformer<F, T>
    [[nodiscard]] constexpr auto transform(F&& f) && noexcept(::foundation::linear::LentNothrowCall<F, T&&>)
        -> Secret<::foundation::linear::lent_result_t<F, T&&>> {
        using R = ::foundation::linear::lent_result_t<F, T&&>;
        static_assert(!std::is_reference_v<R>, "[Capture_Leak_Reference_Return] Secret::transform(f): f"
                                               " must return by value.  A reference return aliases either"
                                               " the moved-from secret storage (UAF) or a member of f's"
                                               " closure (silent declassification bypassing"
                                               " declassify<Policy>).  Change f's return type to a value,"
                                               " or — if the intent is to observe classified data — call"
                                               " declassify<Policy>() first to leave an audit trail.");
        static_assert(!std::is_void_v<R>, "[Capture_Leak_Void_Return] Secret::transform(f): f must"
                                          " return a value.  void → Secret<void> is meaningless; the"
                                          " likely intent is a side-effecting observation on the"
                                          " classified payload — that belongs in declassify<Policy>(),"
                                          " not transform().");
        // The derived Secret is the prvalue of the return, so it is built in
        // the object of the caller, and the result of f is built in its
        // payload.  No local and no parameter holds a copy of the result.
        // The guard clears this payload when the return has built the
        // derived Secret.
        ZeroizeAtEnd_ const clear_after{*this};
        return Secret<R>{::foundation::algebra::graded_from_call,
                         [this, &f]() noexcept(::foundation::linear::LentNothrowCall<F, T&&>) -> R {
                             return ::foundation::linear::call_lent(std::forward<F>(f), std::move(own_payload_()));
                         }};
    }

    // A callable that holds a linear value by value binds to this overload,
    // so the refusal gives its reason (LinearBody of
    // foundation/core/DoorGates.h).  The two twins below hold no such
    // callable, so it gets this reason alone.  The overload tests no call, as
    // the twin of call_lent does.
    template <typename F>
        requires ::foundation::core::LinearBody<F>
    void transform(F&& f) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // A callable that takes the payload by value or by reference to a
    // different type, or whose parameter reflection cannot read, binds to
    // this overload, so the refusal gives its reason.
    template <typename F>
        requires ::foundation::linear::LentCall<F, T&&> && ::foundation::linear::HoldsNoLinearValue<F>
                  && TransformReturnsByValue<F, T> && TransformReturnsNonVoid<F, T>
                  && (!TransformTakesPayloadByReference<F, T>)
    void transform(F&& f) && = delete("[Secret_TransformCopiesPayload] the callable of transform() takes the payload "
                                      "by value or by reference to a different type, and nothing zeroizes that copy "
                                      "at the end of the call.  Take the payload by reference, as T const& or T&&, "
                                      "with one call operator.");

    // A callable that holds a reference or a pointer through which it can
    // write an object outside it binds to this overload, so the refusal
    // gives its reason.
    template <typename F>
        requires ::foundation::linear::LentCall<F, T&&> && ::foundation::linear::HoldsNoLinearValue<F>
                  && TransformReturnsByValue<F, T> && TransformReturnsNonVoid<F, T>
                  && TransformTakesPayloadByReference<F, T> && (!TransformWritesNoOuterObject<F>)
    void transform(F&& f) && = delete("[Secret_TransformWritesOutside] the callable of transform() holds a reference "
                                      "or a pointer through which it can write an object outside it, so the payload "
                                      "could leave with no declassify<Policy>().  Capture each input by value or by "
                                      "reference to const, and return each result: the derived Secret holds it.");

    // Derives a classified value from the payload and keeps this Secret.
    // The callable reads the payload in its place, by reference to const, so
    // the call makes no copy and moves nothing out, and the payload needs no
    // clear.  The rules on the callable are the rules of transform() over
    // T const&.  The derived Secret is the prvalue of the return, and the
    // result of the callable is built in its payload.
    template <typename F>
        requires SecretDeriver<F, T>
    [[nodiscard]] constexpr auto derive(F&& f) const& noexcept(::foundation::linear::LentNothrowCall<F, T const&>)
        -> Secret<::foundation::linear::lent_result_t<F, T const&>> {
        using R = ::foundation::linear::lent_result_t<F, T const&>;
        return Secret<R>{::foundation::algebra::graded_from_call,
                         [this, &f]() noexcept(::foundation::linear::LentNothrowCall<F, T const&>) -> R {
                             return ::foundation::linear::call_lent(std::forward<F>(f), impl_.peek());
                         }};
    }

    // A callable that holds a linear value by value binds to this overload,
    // so the refusal gives its reason (LinearBody of
    // foundation/core/DoorGates.h).  The twin below holds no such callable,
    // so it gets this reason alone.  The overload tests no call, as the twin
    // of call_lent does.
    template <typename F>
        requires ::foundation::core::LinearBody<F>
    void derive(F&& f) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // A callable that holds no linear value and breaks another rule of
    // derive() binds to this overload, so the refusal gives its reason.
    template <typename F>
        requires ::foundation::linear::LentCall<F, T const&> && ::foundation::linear::HoldsNoLinearValue<F>
                  && (!SecretDeriver<F, T>)
    void derive(F&& f) const& = delete("[Secret_DeriveRefused] the callable of derive() takes the payload by reference "
                                       "to T, returns a value, and holds no reference or pointer through which it can "
                                       "write an object outside it.  Capture each input by value or by reference to "
                                       "const, and return each result: the derived Secret holds it.");

    // The length of a classified value is classified.  The deleted
    // accessor gives the reason at a call, and a requires-expression over
    // size() reads false.
    std::size_t size() const = delete("[Secret_LengthRelease] the length of a classified value is classified.  "
                                      "Release it with declassify<secret_policy::LengthOnly>(), so that a "
                                      "search finds each release.");

    // The payload leaves through each admitted policy except LengthOnly,
    // and only from an rvalue.  The requires-clause gates the call, and
    // the assertion below restates the rule in words on purpose: a
    // constraint failure reports only that constraints were not
    // satisfied, which says nothing about what to do instead.  The named
    // diagnostic is what a reader of this body finds.
    template <PayloadDeclassification Policy>
    [[nodiscard]] constexpr T declassify() && noexcept(std::is_nothrow_move_constructible_v<T>) {
        static_assert(std::derived_from<Policy, tags::secret_policy::secret_policy_base>,
                      "fixy::diagnostic [SecretPolicy_NotInBase]: "
                      "Secret::declassify<Policy>() requires Policy to derive "
                      "from fixy::tags::secret_policy::secret_policy_base and to "
                      "have an edge in fixy::tags::secret_policy::admitted_policies. "
                      "Define new policies as `struct MyPolicy final : "
                      "secret_policy_base {};` inside the secret_policy:: "
                      "namespace of fixy/Tags.h and admit each with one edge in "
                      "fixy/Secret.h, so `grep \"declassify<secret_policy::\"` "
                      "enumerates every escape from classification.  Ad-hoc "
                      "policy structs anywhere else in the codebase would "
                      "silently bypass the audit trail.");
        return std::move(impl_).extract();
    }

    // The length leaves only through the LengthOnly policy.  The call
    // does not consume the Secret, because the payload stays classified.
    // An rvalue also binds here, so LengthOnly never releases the payload.
    template <LengthDeclassification Policy>
        requires requires(T const& payload) { payload.size(); }
    [[nodiscard]] constexpr auto declassify() const& noexcept(noexcept(std::declval<T const&>().size())) {
        return impl_.peek().size();
    }

    // Overwrites the payload with zero bytes, through clear_value of
    // foundation/core/Zeroize.h: the kept clear of a trivially copyable
    // payload, or the clear door of its class.  A move and the end of a
    // Secret call it too.  Reaching the mutable storage is admitted here
    // because the substrate's mutation gate also accepts an empty grade,
    // which this confidentiality lattice has, and this class holds the key.
    // The zeroed bytes are still secret, so the grade stays true.
    constexpr void zeroize() noexcept { ::foundation::core::clear_value(impl_.peek_mut(key_{})); }
};

template <typename T, typename... Args>
    requires SecretPayload<T> && std::is_constructible_v<T, Args...>
[[nodiscard]] constexpr Secret<T> mint_secret(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
    return Secret<T>{std::in_place, std::forward<Args>(args)...};
}

// The door of a payload that a call builds.  The mint takes the call by
// value and calls it one time as an rvalue.  The payload is the prvalue of
// the call, so it is built in its place in the Secret.  A call that builds
// the payload in its return statement, as mint_linear does, leaves no copy
// of the payload outside the Secret.
template <SecretPayloadCall Make>
[[nodiscard]] constexpr Secret<::foundation::linear::lent_result_t<Make&&>> mint_secret_from_call(Make make) noexcept {
    ::foundation::linear::lend_kept(make);
    return Secret<::foundation::linear::lent_result_t<Make&&>>{::foundation::algebra::graded_from_call,
                                                               std::move(make)};
}

// True when T, with its references and qualifiers removed, is a Secret.
// One reflection query answers it, so there is no primary-plus-
// specialization ladder to keep in step with the class.  The concept is
// the question.  The value spelling is derived from it and read by
// nothing that gates, because a variable template can be explicitly
// specialized from any translation unit and a concept cannot.

template <typename T>
concept IsSecret = ::foundation::reflect::IsInstanceOf<T, ^^Secret>;

template <typename T>
inline constexpr bool is_secret_v = IsSecret<T>;

// The number of edges of the policy relation.  It is a literal, so that
// no includer walks the namespace.  The check file of this header derives
// the count from the namespace and pins this literal to it, so a new
// policy is a reviewed edit.
inline constexpr std::size_t admitted_policy_count = 6;

}  // namespace fixy
