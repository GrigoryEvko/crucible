#pragma once

// Storage is one atomic variable per template instantiation. It is
// inline, so the linker folds it and every translation unit that
// instantiates the same arguments reads the same atomic.
//
// The instantiation is the key, which is what makes a collision
// impossible: two slots cannot alias unless they name the same
// function and the same argument types, and then they should. The
// price is that nothing can enumerate the slots, so nothing can
// evict them.
//
// The key is stable bit for bit within one build and no further.
// Reflection renders a name in an implementation-specific way, so a
// key computed under a different toolchain is a different key for the
// same computation, and a rename moves the key too.  So the key stays in
// one process: peers that exchange keys need the numbered ids of
// foundation/reflect/NumberedId.h in place of these name ids.

#include <fixy/Core.h>
#include <foundation/contracts/Pre.h>
#include <foundation/diag/RowHash.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/reflect/Hash.h>

#include <cstdint>
#include <meta>
#include <type_traits>

namespace crucible::cipher {

// This type is never defined here and never read. A consumer defines it
// in its own translation unit and reads the body through the Ref that a
// lookup gives.

struct CompiledBody;

// The Ref of a compiled body in a slot of the cache.  The brand states that
// the body has static storage, so the Ref is valid to the end of the process.
using StaticBodyRef = ::fixy::Ref<CompiledBody, ::fixy::StaticStorageBrand>;

// Unconstrained, the parameter would take any structural value at
// all: an integer, a pointer to a global, a pointer to a member
// function. Each of those compiles into a slot that means nothing. A
// pointer to a member function is refused in particular because it
// needs an object argument that the key cannot represent.
//
// The constraint deliberately omits a comparison against nullptr,
// because such a comparison on a function-pointer template argument
// is not reliably a constant expression. The structural check is what
// carries the weight, and a null function pointer has to be cast into
// existence on purpose.

template <auto FnPtr>
concept IsCacheableFunction =
    std::is_pointer_v<decltype(FnPtr)> && std::is_function_v<std::remove_pointer_t<decltype(FnPtr)>>;

// A key that travels must be a function of the computation alone.  The
// key folds the printed name of the function and of each argument type,
// and a closure prints a name that depends on its translation unit.  So
// a function reached through a closure's static invoker, or a signature
// or an argument type that names a closure or an unnamed class, has no
// key.  foundation/reflect/Hash.h reads the structure of each type.  Each
// clause is a concept, so no translation unit can specialize a verdict
// in front of the walk.
template <auto FnPtr, typename... Args>
concept HasStableKeyIdentity = IsCacheableFunction<FnPtr> && ::foundation::reflect::HasStableFunctionIdentity<FnPtr>
                            && ::foundation::reflect::HasStableIdentity<std::remove_pointer_t<decltype(FnPtr)>>
                            && (::foundation::reflect::HasStableIdentity<Args> && ...);

// Unfenced, the row parameter would take any type. A type that is not
// a row folds to a zero contribution, which silently produces a key
// indistinguishable from the row-blind one. And a caller who meant
// the first argument type would find it bound to the row position
// instead, with no diagnostic.
//
// The fence is exact. The effects concept strips cv-qualifiers and
// references, but the row fold matches the bare row type alone, so a
// qualified row would pass that concept and fold to zero.

template <typename R>
concept IsEffectRow = std::is_same_v<R, std::remove_cvref_t<R>> && ::foundation::effects::IsEffectRow<R>;

// The row-aware calls sit beside the row-blind ones rather than
// replacing them. Threading the row through the existing names is not
// available: a new parameter without a default breaks every call
// site, and one with a default silently re-reads an existing call,
// binding the first argument type to the row position. So the two
// families keep separate names, and their slots never alias, not even
// for an empty row.
//
// Both families share one key fold and one slot template.  The row
// position of the row-blind family holds a marker that is not an
// effect row, so no row-aware call can name a row-blind slot.

namespace detail {

struct RowBlind {};

// The seed folds the function's name and its type, and the name is
// what does the real work. The type-derived identifier alone hashes
// the signature, so two different functions of the same signature
// collide on it. The storage slot does not care, because it is keyed
// on the template argument itself, but a key that travels does: two
// unrelated compiled bodies would meet in one slot on the far side.
// The type is folded in as well, so that two functions of the same
// name in different scopes stay apart.
//
// The combiner is order-sensitive, so the row step moves every
// row-aware key away from the row-blind key, even for a row that
// contributes zero.
//
// The refusal stops the fold.  The ids of the fold refuse such a type
// too, so a fold after the refusal gives one more error for the same
// cause.
template <auto FnPtr, typename RowOrBlind, typename... Args>
[[nodiscard]] consteval std::uint64_t cache_key_fold() noexcept {
    if constexpr (::crucible::cipher::HasStableKeyIdentity<FnPtr, Args...>) {
        std::uint64_t k = ::foundation::reflect::stable_function_name_id(^^::foundation::reflect::function_key<FnPtr>);
        k = ::foundation::reflect::combine_ids(
            k, ::foundation::reflect::stable_function_id(^^::foundation::reflect::function_key<FnPtr>));
        if constexpr (!std::is_same_v<RowOrBlind, RowBlind>) {
            k = ::foundation::reflect::combine_ids(k, ::foundation::diag::row_hash_contribution_v<RowOrBlind>);
        }
        ((k = ::foundation::reflect::combine_ids(k, ::foundation::reflect::stable_type_id(^^Args))), ...);
        return k;
    } else {
        static_assert(::crucible::cipher::HasStableKeyIdentity<FnPtr, Args...>,
                      "computation_cache_key: the function, its signature or an argument type has no stable "
                      "identity.  The key folds each printed name, and a closure or an unnamed class prints a name "
                      "that differs between translation units or is shared by different types.  Key a named "
                      "function over named types.");
        return 0;
    }
}

// An empty slot holds no body.  The cell holds the address of the body as
// one word, and the empty word is the empty Option.  A slot lives as long as
// the process, so it holds only a body of static storage: the Ref of a body
// carries StaticStorageBrand, which only ref_of_static gives.
template <auto FnPtr, typename RowOrBlind, typename... Args>
inline ::fixy::Atomic<::fixy::Option<StaticBodyRef>> compiled_body_slot{};

template <auto FnPtr, typename RowOrBlind, typename... Args>
[[nodiscard]] ::fixy::Option<StaticBodyRef> load_slot() noexcept {
    return compiled_body_slot<FnPtr, RowOrBlind, Args...>.load_acquire();
}

// The first writer wins.  A refused swap means that a body is in the slot,
// so a later writer drops the refusal in silence.
template <auto FnPtr, typename RowOrBlind, typename... Args>
void publish_slot(StaticBodyRef body) noexcept {
    static_cast<void>(compiled_body_slot<FnPtr, RowOrBlind, Args...>.cas_acq_rel(
        ::fixy::none, ::fixy::Option<StaticBodyRef>::some(body)));
}

}  // namespace detail

template <auto FnPtr, typename... Args>
    requires IsCacheableFunction<FnPtr>
inline constexpr std::uint64_t computation_cache_key = detail::cache_key_fold<FnPtr, detail::RowBlind, Args...>();

template <auto FnPtr, typename Row, typename... Args>
    requires IsCacheableFunction<FnPtr> && IsEffectRow<Row>
inline constexpr std::uint64_t computation_cache_key_in_row = detail::cache_key_fold<FnPtr, Row, Args...>();

// A miss gives the empty Option.

template <auto FnPtr, typename... Args>
    requires IsCacheableFunction<FnPtr>
[[nodiscard]] ::fixy::Option<StaticBodyRef> lookup_computation_cache() noexcept {
    return detail::load_slot<FnPtr, detail::RowBlind, Args...>();
}

template <auto FnPtr, typename Row, typename... Args>
    requires IsCacheableFunction<FnPtr> && IsEffectRow<Row>
[[nodiscard]] ::fixy::Option<StaticBodyRef> lookup_computation_cache_in_row() noexcept {
    return detail::load_slot<FnPtr, Row, Args...>();
}

// A Ref is never null, so no insert can store a body that reads as a
// miss. A caller that needs to know what is actually cached looks it up
// again after its insert.  An insert takes the Ref of a body of static
// storage, which fixy::ref_of_static gives, because the slot keeps the Ref
// to the end of the process.

template <auto FnPtr, typename... Args>
    requires IsCacheableFunction<FnPtr>
void insert_computation_cache(StaticBodyRef body) noexcept {
    detail::publish_slot<FnPtr, detail::RowBlind, Args...>(body);
}

template <auto FnPtr, typename Row, typename... Args>
    requires IsCacheableFunction<FnPtr> && IsEffectRow<Row>
void insert_computation_cache_in_row(StaticBodyRef body) noexcept {
    detail::publish_slot<FnPtr, Row, Args...>(body);
}

// Nothing evicts a slot. A slot lives as long as the program does, and
// there is no registry through which to reach one.

}  // namespace crucible::cipher
