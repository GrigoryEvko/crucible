// The compile-time checks of fixy/os/GrantKey.h.

#include <fixy/os/GrantKey.h>

#include <fixy/Core.h>

#include <type_traits>

namespace fixy::detail::grant_key_invariants {

namespace sc = ::fixy::atom::syscall;
namespace os = ::foundation::os;

using Grants = ::fixy::Pack<sc::per<sc::SyscallId::mlock>, sc::per<sc::SyscallId::madvise>>;

template <sc::SyscallId S>
concept has_key = requires { typename GrantKey<S>; };

// A key exists only for a call that the two enumerations name.  The vDSO
// read of the CPU is a call of the catalog that no door issues raw.
static_assert(PrimitiveCall<sc::SyscallId::mlock>);
static_assert(!PrimitiveCall<sc::SyscallId::getcpu_vdso>);
static_assert(!has_key<sc::SyscallId::getcpu_vdso>);

// The mint takes a call of its grant set, and only a Pack is a grant set.
static_assert(GrantsCall<sc::SyscallId::mlock, Grants>);
static_assert(GrantsCall<sc::SyscallId::madvise, Grants>);
static_assert(!GrantsCall<sc::SyscallId::munlock, Grants>);
static_assert(!GrantsCall<sc::SyscallId::mlock, sc::per<sc::SyscallId::mlock>>);

// The mint gives the key of its call.
static_assert(std::is_same_v<decltype(mint_grant_key<sc::SyscallId::mlock, Grants>()), GrantKey<sc::SyscallId::mlock>>);
static_assert(GrantKey<sc::SyscallId::mlock>::call == sc::SyscallId::mlock);

// No key comes from a default construction, a braced list or a copy of
// bytes, and a key holds no state.
static_assert(!std::is_default_constructible_v<GrantKey<sc::SyscallId::mlock>>);
static_assert(!std::is_aggregate_v<GrantKey<sc::SyscallId::mlock>>);
static_assert(std::is_empty_v<GrantKey<sc::SyscallId::mlock>>);
static_assert(!std::is_trivially_copyable_v<GrantKey<sc::SyscallId::mlock>>);
static_assert(std::is_nothrow_copy_constructible_v<GrantKey<sc::SyscallId::mlock>>);

// Two keys of two calls are two types, so a door cannot take the key of a
// different call.
static_assert(!std::is_convertible_v<GrantKey<sc::SyscallId::mlock>, GrantKey<sc::SyscallId::madvise>>);

// The primitive issues the call with the name of the key, for each call of
// the doors of fixy/os/Sched.h, fixy/os/CpuPinned.h and fixy/os/Pages.h.
using DoorGrants =
    ::fixy::Pack<sc::per<sc::SyscallId::sched_setaffinity>, sc::per<sc::SyscallId::sched_getaffinity>,
                 sc::per<sc::SyscallId::sched_setattr>, sc::per<sc::SyscallId::sched_getattr>,
                 sc::per<sc::SyscallId::sched_setscheduler>, sc::per<sc::SyscallId::setpriority>,
                 sc::per<sc::SyscallId::mlock>, sc::per<sc::SyscallId::mlock2>, sc::per<sc::SyscallId::munlock>,
                 sc::per<sc::SyscallId::madvise>, sc::per<sc::SyscallId::mincore>, sc::per<sc::SyscallId::prctl>>;

// The key of the primitive that granted_call gives names the call of the
// grant key.
template <sc::SyscallId S>
inline constexpr os::Syscall granted_v = decltype(granted_call(mint_grant_key<S, DoorGrants>()))::call;

static_assert(granted_v<sc::SyscallId::sched_setaffinity> == os::Syscall::sched_setaffinity);
static_assert(granted_v<sc::SyscallId::sched_getaffinity> == os::Syscall::sched_getaffinity);
static_assert(granted_v<sc::SyscallId::sched_setattr> == os::Syscall::sched_setattr);
static_assert(granted_v<sc::SyscallId::sched_getattr> == os::Syscall::sched_getattr);
static_assert(granted_v<sc::SyscallId::sched_setscheduler> == os::Syscall::sched_setscheduler);
static_assert(granted_v<sc::SyscallId::setpriority> == os::Syscall::setpriority);
static_assert(granted_v<sc::SyscallId::mlock> == os::Syscall::mlock);
static_assert(granted_v<sc::SyscallId::mlock2> == os::Syscall::mlock2);
static_assert(granted_v<sc::SyscallId::munlock> == os::Syscall::munlock);
static_assert(granted_v<sc::SyscallId::madvise> == os::Syscall::madvise);
static_assert(granted_v<sc::SyscallId::mincore> == os::Syscall::mincore);
static_assert(granted_v<sc::SyscallId::prctl> == os::Syscall::prctl);
// A key set holds one or more distinct calls of the primitive.
static_assert(GrantCallSet<sc::SyscallId::mlock, sc::SyscallId::madvise>);
static_assert(!GrantCallSet<>);
static_assert(!GrantCallSet<sc::SyscallId::mlock, sc::SyscallId::mlock>);
static_assert(!GrantCallSet<sc::SyscallId::mlock, sc::SyscallId::getcpu_vdso>);

using LockSet = GrantKeySet<sc::SyscallId::mlock, sc::SyscallId::madvise>;

// A set comes only from its keys: no default construction, no braced list,
// no copy of bytes, and no conversion of one key to a set.  It holds no state,
// and it copies as its keys copy.
static_assert(!std::is_default_constructible_v<LockSet>);
static_assert(!std::is_aggregate_v<LockSet>);
static_assert(!std::is_trivially_copyable_v<LockSet>);
static_assert(!std::is_convertible_v<GrantKey<sc::SyscallId::mlock>, GrantKeySet<sc::SyscallId::mlock>>);
static_assert(std::is_constructible_v<LockSet, GrantKey<sc::SyscallId::mlock>, GrantKey<sc::SyscallId::madvise>>);
static_assert(!std::is_constructible_v<LockSet, GrantKey<sc::SyscallId::madvise>, GrantKey<sc::SyscallId::mlock>>);
static_assert(std::is_empty_v<LockSet>);
static_assert(std::is_nothrow_copy_constructible_v<LockSet>);

// key gives the key of a call of the set, and subset a set of its calls in the
// order that the subset names.
template <class Set, sc::SyscallId S>
concept gives_key = requires(Set const& set) { set.template key<S>(); };
template <class Set, sc::SyscallId... Fewer>
concept gives_subset = requires(Set const& set) { set.template subset<Fewer...>(); };
static_assert(gives_key<LockSet, sc::SyscallId::mlock>);
static_assert(!gives_key<LockSet, sc::SyscallId::munlock>);
static_assert(gives_subset<LockSet, sc::SyscallId::madvise>);
static_assert(gives_subset<LockSet, sc::SyscallId::madvise, sc::SyscallId::mlock>);
static_assert(!gives_subset<LockSet, sc::SyscallId::munlock>);
static_assert(!gives_subset<LockSet, sc::SyscallId::mlock, sc::SyscallId::mlock>);
static_assert(!gives_subset<LockSet>);
static_assert(std::is_same_v<decltype(std::declval<LockSet const&>().key<sc::SyscallId::madvise>()),
                             GrantKey<sc::SyscallId::madvise>>);
static_assert(
    std::is_same_v<decltype(std::declval<LockSet const&>().subset<sc::SyscallId::madvise, sc::SyscallId::mlock>()),
                   GrantKeySet<sc::SyscallId::madvise, sc::SyscallId::mlock>>);

// A key of the primitive comes only from a grant or a source of a door file.
static_assert(!std::is_default_constructible_v<os::SyscallKey<os::Syscall::read>>);
static_assert(!std::is_trivially_copyable_v<os::SyscallKey<os::Syscall::read>>);

}  // namespace fixy::detail::grant_key_invariants
