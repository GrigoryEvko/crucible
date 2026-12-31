#pragma once

// Grant keys
//   A GrantKey<S> is the proof that a grant set holds the system call S, or
//   that the effect row of a context admits it.  Only the two mints make a
//   key.  mint_grant_key<S, Grants>() refuses a call that the Pack Grants does
//   not hold, and a Pack that no module states as a grant set.  Grants is a
//   Pack of the atoms syscall::per of fixy/atoms/Syscall.h, such as the grant
//   alias of a module.
//   mint_grant_key<S>(ctx) refuses a context whose row does not admit the row
//   of the atom per<S>, so a door that takes a context makes the key of each
//   call that it issues from that context.  The type of a key names its call
//   for each of the two mints.
//
//   Each helper NAME_sys of fixy/os/Sched.h, fixy/os/CpuPinned.h and
//   fixy/os/Pages.h takes the key of its call, and each public door of the
//   three headers takes the key of each call that it issues.  So the type of
//   a key at the call of a door names each system call of the door, and a
//   reader of the call needs no walk of the body of the door.
//
//   granted_call(key) gives the key of the primitive (SyscallKey of
//   foundation/os/Syscall.h) for the enumerator of foundation::os::Syscall
//   with the name of S, so a helper issues the call of its key with
//   raw_syscall(granted_call(key), ...).  It makes that key through the one
//   specialization of SyscallKeyGrant below.  SyscallId and Syscall are two
//   enumerations: the atom catalog names each call that a context can admit,
//   and the primitive names each call that a door issues raw.  A key exists
//   only for a call that the two enumerations name.
//
//   A key holds no state.  It is a fact about a grant set, and not a
//   resource, so a copy of it is permitted.  A copy of bytes makes no key.
//
//   Some sources make a key with no grant set and no context.  Each one is a
//   friend of GrantKey, makes only the keys that it names, and has one friend
//   of its own:
//   - OwnerDoorFutexKey of fixy/os/SpinLock.h makes the key of futex, for the
//     door of a blocking Locked at the start or the end of its owner.  The
//     owners row of StartOrEndOwner in utils/rule-table.txt seals that door.
//   - CalibrationClockKey of src/fixy/os/SpinBudget.cpp makes the key of
//     clock_gettime, for the read of the clock of the start-up hook of the
//     spin budget.  The class is in that file only.
//   - MappingReleaseKey of fixy/os/OwnedMmap.h makes the key of munmap, for
//     the release of an OwnedMmap, whose owner state cannot hold a key.
//   - LoadProbeKey of src/fixy/os/Topology.cpp makes the keys of getpid and
//     sched_getaffinity, for the count of the CPUs of the process before main.
//   - ShutDownKey of fixy/os/Socket.h makes the key of shutdown, for the end
//     of the write half of a stream socket, whose end policy takes the number
//     alone.
//   - DescriptorDropKey of src/fixy/os/Fd.cpp makes the key of close, for the
//     end of a descriptor in the drop of its owner, whose owner state cannot
//     hold a key.  The class is in that file only.
//   GrantKey<S>::of_ordered_ends(authority) makes the key of io_uring_enter
//   for a class of the base that gives the ends of its requests in the order
//   of the requests.  The call lifts Nondet, because its ends come in the order
//   of the schedule.  The batch of durable files (fixy/os/DurableBatch.h) waits
//   for all ends and gives each one at the place of its file, so its context
//   needs no Nondet.  Only that class makes the authority that the door takes.

#include <fixy/atoms/Syscall.h>
#include <foundation/ByteSeal.h>
#include <foundation/NoObject.h>
#include <foundation/algebra/Graded.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Lift.h>
#include <foundation/os/Syscall.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeList.h>

#include <type_traits>

namespace fixy {

namespace detail {

// The identifier of the enumerator S of SyscallId.  Each value of SyscallId
// is an enumerator, so the empty fallback never occurs.
template <::fixy::atom::syscall::SyscallId S>
inline constexpr ::foundation::core::TextView grant_call_name_v =
    ::foundation::core::enumerator_name_text(S).value_or(::foundation::core::TextView{});

}  // namespace detail

// True when the primitive raw_syscall issues the call S: the enumeration
// Syscall of foundation/os/Syscall.h has an enumerator with the name of S.
template <::fixy::atom::syscall::SyscallId S>
concept PrimitiveCall =
    ::foundation::core::has_enumerator_named<::foundation::os::Syscall>(detail::grant_call_name_v<S>);

// Grant sets
//   A Pack is a grant set only when a module states it.  GrantSet<Grants> is
//   not stated for each Pack, and a module that mints keys from a Pack of its
//   own states that Pack with a specialization in its own file, at the scope
//   of the global namespace:
//     template <>
//     struct fixy::GrantSet<MODULE_ATOMS> final {
//         static constexpr bool is_stated = true;
//     };
//   The home row of GrantSet in utils/rule-table.txt names those files, so
//   the rule home refuses a specialization in each other file, and a Pack
//   that no module states mints no key.  A Pack is a type of its atoms, so an
//   equal Pack in a different file is the same grant set.
template <class Grants>
struct GrantSet {
    static constexpr bool is_stated = false;
};

// True when the Pack Grants is a grant set that a module states, holds the
// atom of the call S, and the primitive issues S.
template <::fixy::atom::syscall::SyscallId S, class Grants>
concept GrantsCall = ::foundation::reflect::PackType<Grants> && PrimitiveCall<S> && GrantSet<Grants>::is_stated
                  && ::foundation::reflect::pack_contains_v<::fixy::atom::syscall::per<S>, Grants>;

// True when the effect row of the context Ctx admits the row of the atom of
// the call S, and the primitive issues S.
template <::fixy::atom::syscall::SyscallId S, class Ctx>
concept ContextAdmitsCall =
    ::foundation::effects::IsCtx<Ctx> && PrimitiveCall<S>
    && ::foundation::effects::CtxAdmits<Ctx, ::foundation::effects::lift_row_t<::fixy::atom::syscall::per<S>>>;

template <::fixy::atom::syscall::SyscallId S>
    requires PrimitiveCall<S>
class GrantKey;

namespace spin::detail {
class OwnerDoorFutexKey;
}  // namespace spin::detail

namespace time::detail {
class CalibrationClockKey;
}  // namespace time::detail

namespace mmap::detail {
class MappingReleaseKey;
}  // namespace mmap::detail

namespace topology::detail {
class LoadProbeKey;
}  // namespace topology::detail

namespace net::detail {
class ShutDownKey;
}  // namespace net::detail

namespace fs::detail {
class DescriptorDropKey;
}  // namespace fs::detail

// Makes the key of the call S from the grant set Grants.  A call that Grants
// does not hold is a compile error: add the atom per<S> to the grant set of
// the module, and do not make a second grant set for one call.  A Pack that
// no module states is a compile error too (the grant sets).
template <::fixy::atom::syscall::SyscallId S, class Grants>
    requires GrantsCall<S, Grants>
[[nodiscard]] constexpr auto mint_grant_key() noexcept -> GrantKey<S>;

// Makes the key of the call S from the context of a door.  A context whose row
// does not admit the row of the call is a compile error: give the door a
// context with the effects of the family of the call.
template <::fixy::atom::syscall::SyscallId S, class Ctx>
    requires ContextAdmitsCall<S, Ctx>
[[nodiscard]] constexpr auto mint_grant_key(Ctx const& ctx) noexcept -> GrantKey<S>;

template <::fixy::atom::syscall::SyscallId S>
    requires PrimitiveCall<S>
class GrantKey final {
public:
    // The system call of the key.
    static constexpr ::fixy::atom::syscall::SyscallId call = S;

    // The key of io_uring_enter for a class of the base that gives the ends of
    // its requests in the order of the requests (the sources with no context).
    // The door takes the authority of that class, which only the class makes.
    template <class Requests>
        requires(S == ::fixy::atom::syscall::SyscallId::io_uring_enter
                 && std::is_class_v<Requests> && ::foundation::reflect::is_class_of_the_base_(^^Requests))
    [[nodiscard]] static constexpr GrantKey
    of_ordered_ends(::foundation::algebra::grade_key<Requests> const& /*authority*/) noexcept {
        return GrantKey{};
    }

private:
    constexpr GrantKey() noexcept = default;

    template <::fixy::atom::syscall::SyscallId Call, class Grants>
        requires GrantsCall<Call, Grants>
    friend constexpr auto mint_grant_key() noexcept -> GrantKey<Call>;
    template <::fixy::atom::syscall::SyscallId Call, class Ctx>
        requires ContextAdmitsCall<Call, Ctx>
    friend constexpr auto mint_grant_key(Ctx const& ctx) noexcept -> GrantKey<Call>;
    // The key of futex of the door of a blocking Locked with no context
    // (with_at_owner_start_or_end of fixy/os/SpinLock.h).
    friend class ::fixy::spin::detail::OwnerDoorFutexKey;
    // The key of clock_gettime of the start-up hook of the spin budget, which
    // has no context (src/fixy/os/SpinBudget.cpp).
    friend class ::fixy::time::detail::CalibrationClockKey;
    // The key of munmap of the release of an OwnedMmap, whose owner state
    // cannot hold a key (fixy/os/OwnedMmap.h).
    friend class ::fixy::mmap::detail::MappingReleaseKey;
    // The keys of getpid and sched_getaffinity of the load-time count of the
    // CPUs of the process, which runs before main with no context
    // (src/fixy/os/Topology.cpp).
    friend class ::fixy::topology::detail::LoadProbeKey;
    // The key of shutdown of the end of the write half of a stream socket,
    // whose end policy takes the number alone (fixy/os/Socket.h).
    friend class ::fixy::net::detail::ShutDownKey;
    // The key of close of the end of a descriptor in the drop of its owner,
    // whose owner state cannot hold a key (src/fixy/os/Fd.cpp).
    friend class ::fixy::fs::detail::DescriptorDropKey;

    // A copy of bytes builds no key, so each key comes from the mint
    // (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

template <::fixy::atom::syscall::SyscallId S, class Grants>
    requires GrantsCall<S, Grants>
[[nodiscard]] constexpr auto mint_grant_key() noexcept -> GrantKey<S> {
    return GrantKey<S>{};
}

template <::fixy::atom::syscall::SyscallId S, class Ctx>
    requires ContextAdmitsCall<S, Ctx>
[[nodiscard]] constexpr auto mint_grant_key(Ctx const& /*ctx*/) noexcept -> GrantKey<S> {
    return GrantKey<S>{};
}

// Key sets
//   A GrantKeySet<Calls...> holds one key for each of its calls, so a helper
//   that issues some calls takes one parameter.  The set gives no new
//   authority: its constructor takes the keys, and only a mint makes a key.
//   key<S>() gives the key of one of its calls, and subset<Fewer...>() gives
//   a set of some of its calls.  A call outside the set is a compile error
//   for each of the two.  The set copies as its keys copy, and a copy of bytes
//   builds no set, because a copy of bytes builds no key.

namespace detail {

// True when no call of Calls stands twice in it.  Complexity: quadratic in
// the count of the calls.
template <::fixy::atom::syscall::SyscallId... Calls>
[[nodiscard]] consteval bool are_distinct_calls_() noexcept {
    ::fixy::atom::syscall::SyscallId const calls[] = {Calls...};
    std::size_t const count = sizeof...(Calls);
    for (std::size_t first = 0; first < count; ++first) {
        for (std::size_t second = first + 1; second < count; ++second) {
            if (calls[first] == calls[second]) return false;
        }
    }
    return true;
}

// True when Call is one of Calls.  Complexity: linear in the count of the
// calls.
template <::fixy::atom::syscall::SyscallId Call, ::fixy::atom::syscall::SyscallId... Calls>
inline constexpr bool holds_call_v = ((Call == Calls) || ...);

// The slot of the key of one call of a set.  The calls of a set are distinct,
// so each slot is a distinct base.
template <::fixy::atom::syscall::SyscallId S>
struct GrantKeySlot {
    [[no_unique_address]] GrantKey<S> key_;
};

}  // namespace detail

// True when Calls is a set of calls: one call or more, no call twice, and
// each one a call of the primitive.
template <::fixy::atom::syscall::SyscallId... Calls>
concept GrantCallSet = sizeof...(Calls) > 0 && (PrimitiveCall<Calls> && ...) && detail::are_distinct_calls_<Calls...>();

// True when Calls is a set of calls, Ctx is a context, and the effect row of
// Ctx admits the row of the atom of each call.  The fold over the calls
// requires a context too, but a fold states nothing for an empty pack, so the
// concept states IsCtx itself.
template <class Ctx, ::fixy::atom::syscall::SyscallId... Calls>
concept ContextAdmitsCallSet =
    GrantCallSet<Calls...> && ::foundation::effects::IsCtx<Ctx> && (ContextAdmitsCall<Calls, Ctx> && ...);

template <::fixy::atom::syscall::SyscallId... Calls>
    requires GrantCallSet<Calls...>
class GrantKeySet final : private detail::GrantKeySlot<Calls>... {
public:
    constexpr explicit GrantKeySet(GrantKey<Calls>... keys) noexcept : detail::GrantKeySlot<Calls>{keys}... {}

    // The key of the call S of the set.
    template <::fixy::atom::syscall::SyscallId S>
        requires detail::holds_call_v<S, Calls...>
    [[nodiscard]] constexpr GrantKey<S> key() const noexcept {
        return static_cast<detail::GrantKeySlot<S> const&>(*this).key_;
    }

    // The set of the calls Fewer, each one a call of this set.
    template <::fixy::atom::syscall::SyscallId... Fewer>
        requires GrantCallSet<Fewer...> && (detail::holds_call_v<Fewer, Calls...> && ...)
    [[nodiscard]] constexpr GrantKeySet<Fewer...> subset() const noexcept {
        return GrantKeySet<Fewer...>{key<Fewer>()...};
    }
};

// Makes the set of the keys of the calls Calls from the context of a door,
// with one mint_grant_key for each call.  A context whose row does not admit
// the row of one call is a compile error, and so is a call that stands twice.
template <::fixy::atom::syscall::SyscallId... Calls, class Ctx>
    requires ContextAdmitsCallSet<Ctx, Calls...>
[[nodiscard]] constexpr auto mint_grant_keys(Ctx const& ctx) noexcept -> GrantKeySet<Calls...> {
    return GrantKeySet<Calls...>{mint_grant_key<Calls>(ctx)...};
}

namespace detail {

// The enumerator of the primitive with the name of the call S.  PrimitiveCall
// holds for each key, so the fallback never occurs.
template <::fixy::atom::syscall::SyscallId S>
inline constexpr ::foundation::os::Syscall primitive_call_v =
    ::foundation::core::enumerator_named<::foundation::os::Syscall>(grant_call_name_v<S>)
        .value_or(::foundation::os::Syscall{});

// The grant of fixy in the grant template of foundation/os/Syscall.h.  It
// names the one specialization below, and holds no value.
struct GrantKeyGrant final {};

}  // namespace detail

// The key of the primitive for the call of the grant key (foundation/os/Syscall.h).
// raw_syscall takes it, so the number of the call comes from the key.
template <::fixy::atom::syscall::SyscallId S>
[[nodiscard]] constexpr auto granted_call(GrantKey<S> key) noexcept
    -> ::foundation::os::SyscallKey<detail::primitive_call_v<S>>;

}  // namespace fixy

// The one specialization of the grant template of foundation/os/Syscall.h.
// An owner row of the rule home in utils/rule-table.txt names this header as
// its one home.  Its member is private, and its one friend is granted_call, so
// a key of the primitive comes from a grant key.  No object of the class
// exists.
template <>
struct foundation::os::SyscallKeyGrant<::fixy::detail::GrantKeyGrant> final
    : ::foundation::NoObject<SyscallKeyGrant<::fixy::detail::GrantKeyGrant>> {
private:
    template <::fixy::atom::syscall::SyscallId S>
    friend constexpr auto ::fixy::granted_call(::fixy::GrantKey<S> key) noexcept
        -> ::foundation::os::SyscallKey<::fixy::detail::primitive_call_v<S>>;

    template <Syscall Call>
    [[nodiscard]] static constexpr SyscallKey<Call> make_() noexcept {
        return SyscallKey<Call>{};
    }
};

namespace fixy {

template <::fixy::atom::syscall::SyscallId S>
constexpr auto granted_call(GrantKey<S> /*key*/) noexcept -> ::foundation::os::SyscallKey<detail::primitive_call_v<S>> {
    return ::foundation::os::SyscallKeyGrant<detail::GrantKeyGrant>::make_<detail::primitive_call_v<S>>();
}

}  // namespace fixy
