#pragma once

// The share, the guard and the pool of a region.  A share is a copyable
// proof of a read of the region that an exclusive Permission names.  A
// guard is the lifetime of one share, and a pool counts the shares of one
// exclusive and gives the exclusive back when no share is out.  The token,
// the tag tree, the rows and the split and combine mints are in
// foundation/permissions/Permission.h.
//
// Fractional permissions generalize the binary own-or-not of plain
// separation logic to a share `e ↦_p v` for 0 < p ≤ 1.  A share of 1 is
// exclusive read-write, anything less is shared read, and shares summing
// to 1 recover the exclusive.  The split-merge law
// `e ↦_(p+q) v ⟺ e ↦_p v * e ↦_q v` is what licenses handing shares out
// and taking them back.
//
// The proof of a share and the lifetime of a share are separate objects
// here: the token below is the proof, and the guard further down is the
// lifetime.  Both carry the brand of the exclusive they came from, so a
// share of one region is not a share of another region of the same tag.

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/Graded.h>
#include <foundation/algebra/lattices/DualLattice.h>
#include <foundation/algebra/lattices/FractionalLattice.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Identity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Text.h>
#include <foundation/diag/RowHash.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Fwd.h>
#include <foundation/permissions/Permission.h>
#include <foundation/reflect/Instance.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <meta>
#include <new>
#include <type_traits>
#include <utility>

namespace foundation::permissions {

template <typename Tag, typename Brand = ::foundation::brand::DefaultBrand>
class SharedPermissionGuard;
template <typename Tag, typename Brand = ::foundation::brand::DefaultBrand>
class SharedPermissionPool;
template <typename Tag, typename Brand = ::foundation::brand::DefaultBrand>
class ExclusiveLease;

template <typename T>
concept IsSharedPermission = ::foundation::reflect::IsInstanceOf<T, ^^SharedPermission>;

// The region tag of a share.  The extractor is constrained on its own
// predicate, as permission_tag_t of foundation/permissions/Permission.h
// is, so a type of the other kind, or of no kind, is refused at the alias
// and does not become void.
template <typename T>
    requires IsSharedPermission<T>
using shared_permission_tag_t = typename std::remove_cvref_t<T>::tag_type;

template <typename T, typename Tag>
concept IsSharedPermissionFor = IsSharedPermission<T> && std::is_same_v<shared_permission_tag_t<T>, Tag>;

// The fit of one share call: a permission, with one context or none in
// front of it.  A context must admit the row of the tag of the permission.
template <typename... Args>
concept PermissionShareArgs = detail::MintArgs<1, 1, Args...>
                           && (detail::leading_ctx_count({^^Args...}) == 0
                               || detail::CtxAdmitsEach<Args...[0], detail::perm_tag_t<Args...[1]>>);

// The share ends the exclusive token, which it takes by an unnamed parameter,
// and mints a share of the region.  The mark detach_door on this first
// declaration tells the rule must-consume of the quarantine plugin that the
// call ends the token, and GCC joins the attributes of the definition to it.
template <typename... Args>
    requires PermissionShareArgs<Args...>
[[= ::foundation::linear::detach_door{}]] [[nodiscard]] constexpr SharedPermission<
    detail::perm_tag_t<Args...[sizeof...(Args) - 1]>, detail::perm_brand_t<Args...[sizeof...(Args) - 1]>>
    mint_permission_share(Args&&...) noexcept;

// A share is the authority to read a region, so it carries the annotation
// authority too.  A copy of a share proves nothing more than the share, so
// a share is not linear.
template <typename Tag, typename Brand>
class [[nodiscard]][[= ::foundation::linear::authority{}]][[= ::foundation::lifetime::no_start_over_bytes{}]]
    SharedPermission {
    static_assert(::foundation::brand::IsBrand<Brand>, "SharedPermission<Tag, Brand>: Brand must be an empty class "
                                                       "type: the closure of a mint's fresh lambda, or DefaultBrand.");

    constexpr SharedPermission() noexcept = default;

    template <typename T, typename B>
    friend class SharedPermissionGuard;

    template <typename... Args>
        requires PermissionShareArgs<Args...>
    friend constexpr SharedPermission<detail::perm_tag_t<Args...[sizeof...(Args) - 1]>,
                                      detail::perm_brand_t<Args...[sizeof...(Args) - 1]>>
    mint_permission_share(Args&&...) noexcept;

public:
    using tag_type = Tag;
    using brand_type = Brand;

    // The token confers nothing: the class is empty and exposes no
    // accessor.  The object that stands for a live shared read is the
    // guard, whose lifetime is the pool's refcount.  A token copied out
    // of a guard and stashed past that guard's destruction is therefore
    // not a stale read-proof, because it was never a read-proof.  Code
    // gates access on holding a guard.
    static constexpr bool confers_runtime_access = false;

    // Modelling this token as a graded value carrying its own share
    // would cost every instance its empty layout, and would put the
    // share in the wrong place: the authoritative share count is the
    // pool's atomic state, not anything an individual token knows.  The
    // alias exists only so the token introspects like the other graded
    // wrappers.  Its value type is the tag, because the proof's value is
    // its identity.  A larger share is the stronger claim.  The lattice is
    // the order dual of the shares, because Graded asks for that
    // orientation of a grade stored beside a value.
    using value_type = Tag;
    using lattice_type =
        ::foundation::algebra::lattices::DualLattice<::foundation::algebra::lattices::FractionalLattice>;
    static constexpr ::foundation::algebra::ModalityKind modality = ::foundation::algebra::ModalityKind::Absolute;
    using graded_type = ::foundation::algebra::Graded<::foundation::algebra::ModalityKind::Absolute, lattice_type, Tag>;

    // No conversion drops the brand of a share.  A share of one region is
    // never a share of the erased identity, which every region of the tag
    // shares.
    // The constructors and the destructor are trivial, so the ABI passes a
    // share in a register.  The assignments are user-provided, so the
    // share is not trivially copyable, and std::bit_cast builds no share
    // from a byte.
    constexpr SharedPermission(const SharedPermission&) noexcept = default;
    constexpr SharedPermission(SharedPermission&&) noexcept = default;
    constexpr SharedPermission& operator=(const SharedPermission&) noexcept { return *this; }
    constexpr SharedPermission& operator=(SharedPermission&&) noexcept { return *this; }
    ~SharedPermission() = default;

    [[nodiscard]] static consteval ::foundation::core::TextView value_type_name() noexcept {
        return graded_type::value_type_name();
    }
    [[nodiscard]] static consteval ::foundation::core::TextView lattice_name() noexcept {
        return graded_type::lattice_name();
    }
};

namespace detail {

// The count of the shares of a pool and its exclusive-out bit, on a line of
// their own.  The pool derives from this class, and a guard holds a Ref of
// it.  A Ref of the whole pool would complete the pool inside the guard, and
// the doors of the pool name an Option of the guard, so each class would
// complete the other.  The class states the brand of its pool, so the Ref of
// a guard carries that brand.  The state gates nothing: only a pool makes a
// guard, and only the pool and its guards reach the state of the pool.  So
// its constructor is public, and its destructor is protected, so no object
// of it lives outside a pool.
template <typename Tag, typename Brand>
class SharedPoolState {
public:
    using brand_type = Brand;

    constexpr SharedPoolState() noexcept = default;
    SharedPoolState(SharedPoolState const&) = delete("the state of a pool lives in its pool, whose address names it");
    SharedPoolState& operator=(SharedPoolState const&) = delete("the state of a pool lives in its pool");

protected:
    // The destructor is user-provided, so the class is not trivially copyable
    // and no byte route, such as std::bit_cast, builds a state.
    ~SharedPoolState() {}

    // The count of the shares and the exclusive-out bit.  It is mutable, so a
    // guard gives its share back through its Ref to const, which reaches no
    // other part of the pool.
    alignas(64) mutable ::foundation::core::Atomic<std::uint64_t> state_{std::uint64_t{0}};

    friend class SharedPermissionGuard<Tag, Brand>;
};

}  // namespace detail

// The destructor gives the share back to the pool, so the end of the scope
// of a guard is its named door.
// A guard holds a Ref of the state of its pool, which each thread that holds
// a share writes with atomic steps by design.  So the guard moves between
// threads, and two threads read it at once, as its tag does: it states
// sendable{} and shareable{} (foundation/Transfer.h, rule 5).  The Ref is a
// borrow of the pool, so the rule view-escape refuses a use of a guard after
// the scope of its pool, and a guard that a function gives back from a frame
// that owns the pool.  The guard conveys the authority of its share, and it
// does not copy.  Many holders hold a share at one time, so the guard states
// shares{}: it proves no door that writes the plain parts of a class, and
// only the result of a claim door keeps it (the share of
// foundation/Transfer.h).
template <typename Tag, typename Brand>
class [[nodiscard]][[= ::foundation::linear::scope_end_door{}]][[= ::foundation::transfer::sendable{}]]
                   [[= ::foundation::transfer::shareable{}]][[= ::foundation::linear::authority{}]]
                   [[= ::foundation::transfer::shares{}]] SharedPermissionGuard {
    using StateRef = ::foundation::core::Ref<detail::SharedPoolState<Tag, Brand> const, Brand>;

    // The state of the pool, through a Ref to const: the guard writes only
    // the count, a mutable atomic cell, and never the parked permission.  A
    // move leaves no state in the source.
    ::foundation::core::Option<StateRef> pool_state_{::foundation::core::none};

    // The guard is a friend of its pool, so it reaches the private base of the
    // pool that holds the state.  The parameter is a reference that is not
    // const: a move of a guard then finds no conversion to a pool to test, so
    // the pool and the Option of a guard in its doors do not complete each
    // other.
    constexpr explicit SharedPermissionGuard(SharedPermissionPool<Tag, Brand>& pool) noexcept
        : pool_state_{::foundation::core::Option<StateRef>::some(
              ::foundation::core::to(static_cast<detail::SharedPoolState<Tag, Brand> const&>(pool)))} {}
    friend class SharedPermissionPool<Tag, Brand>;

public:
    using tag_type = Tag;
    using brand_type = Brand;

    SharedPermissionGuard(const SharedPermissionGuard&) =
        delete("RAII guard owns one outstanding share — copy would double-count");
    SharedPermissionGuard& operator=(const SharedPermissionGuard&) =
        delete("RAII guard owns one outstanding share — assignment would double-count");
    constexpr SharedPermissionGuard(SharedPermissionGuard&& other) noexcept : pool_state_{other.pool_state_.take()} {}
    SharedPermissionGuard& operator=(SharedPermissionGuard&&) =
        delete("RAII guard's lifetime is fixed at construction; reassignment would double-decrement");

    ~SharedPermissionGuard();

    // The guard is the lifetime of one share, and the pool refuses to end
    // while a share is out.  A guard on the heap has no scope that ends
    // it, so a leaked guard keeps its share out: try_upgrade never
    // succeeds, and the pool aborts when it ends.  The Option that lend
    // returns builds the guard in its storage with the global placement
    // new, which these deletions do not refuse.
    static void* operator new(std::size_t) =
        delete("a SharedPermissionGuard lives in the scope that holds its share, not on the heap");
    static void* operator new[](std::size_t) =
        delete("a SharedPermissionGuard lives in the scope that holds its share, not on the heap");
    static void* operator new(std::size_t, std::align_val_t) =
        delete("a SharedPermissionGuard lives in the scope that holds its share, not on the heap");
    static void* operator new[](std::size_t, std::align_val_t) =
        delete("a SharedPermissionGuard lives in the scope that holds its share, not on the heap");
    static void operator delete(void*) = delete;
    static void operator delete[](void*) = delete;
    static void operator delete(void*, std::align_val_t) = delete;
    static void operator delete[](void*, std::align_val_t) = delete;

    // The ref-qualifier pair is the enforcement, not a lifetime
    // annotation.  The token this returns is a proof that the guard's
    // share is outstanding, so it must not be minted from a guard that
    // is about to die: `pool.lend(ctx).expect(why).token()` would hand back a
    // proof of a share released at the end of the statement.  No
    // annotation can be written on the implicit object parameter at all,
    // so the qualifier carries the claim instead.
    //
    // Measured: `const&` alone does NOT close this, because a const
    // lvalue reference binds an rvalue, so a const-ref-qualified member
    // is callable on a temporary.  Only the deleted `const&&` twin
    // refuses it, which is the same mechanism the borrow factories use.
    //
    // The Option that lend returns has no operator* and no operator->, so
    // no pointer to the guard of a temporary Option reaches this member.
    // A loop over the Option binds the Option to a name for the loop, so
    // the guard lives as long as the body that reads it.
    [[nodiscard]] constexpr SharedPermission<Tag, Brand> token() const& noexcept {
        return SharedPermission<Tag, Brand>{};
    }

    constexpr SharedPermission<Tag, Brand> token() const&& = delete(
        "a share proof minted from a temporary guard outlives the share; bind the guard to a name that "
        "outlives the token");

    [[nodiscard]] constexpr bool holds_share() const noexcept { return pool_state_.is_some(); }

    // True when this guard holds a share of that one pool.  A door that
    // pairs a guard with the region of a pool asks this, so a guard of one
    // pool never stands in for another pool of the same type.  Two pools
    // are one type when they share a brand, as two pools minted at one
    // site or two pools on the erased brand do.
    [[nodiscard]] constexpr bool is_share_of(SharedPermissionPool<Tag, Brand> const& pool) const noexcept {
        detail::SharedPoolState<Tag, Brand> const& state = pool;
        ::foundation::core::Option<StateRef> const named =
            ::foundation::core::Option<StateRef>::some(::foundation::core::to(state));
        return ::foundation::core::same_target(pool_state_, named);
    }
};

// Lease.  The exclusive of a pool while it is out of the pool.
// try_upgrade gives it, and deposit_exclusive takes only it, so a token that
// did not come out of the pool, such as the root of a second run of the call
// site of the first root, has no door into the pool.  Two pools of one call
// site have one type, and only a run-time identity tells them apart (fact 2
// of foundation/Brand.h).  So each pool mints an Identity
// (foundation/core/Identity.h) when it is built, and its lease holds that
// Identity as a right of one holder (UniqueIdentity), as a read loan of
// foundation/permissions/ReadView.h does.  The deposit compares the two.
//
// The Identity closes three routes that an address word leaves open.  A move
// leaves no Identity under the old name.  leave_pool, which the deposit
// calls too, moves the Identity out of the lease, so the name of the caller
// holds none after the door, also when a callee takes the lease by
// reference.  A pool built later at the address of an ended pool has a fresh
// Identity, so the lease of the ended pool does not fit it.
//
// A lease is linear, as the token in it is: each path gives it back to its
// pool, or takes the token out for good (leave_pool).  A pool whose lease
// left for good lends no share again.  A lease moves to another thread as
// its token does, and it is not Shareable, for the reason of the token.
template <typename Tag, typename Brand>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::authority{}]]
                   [[= ::foundation::transfer::not_shareable{}]] ExclusiveLease {
    [[no_unique_address]] Permission<Tag, Brand> exclusive_;
    // The Identity of the pool, which no code builds from bytes (its seal).
    ::foundation::core::UniqueIdentity identity_;

    [[nodiscard]] ExclusiveLease(Permission<Tag, Brand>&& exclusive,
                                 SharedPermissionPool<Tag, Brand> const& pool) noexcept
        : exclusive_{std::move(exclusive)}, identity_{pool.identity_} {}
    friend class SharedPermissionPool<Tag, Brand>;

public:
    using tag_type = Tag;
    using brand_type = Brand;

    ExclusiveLease(ExclusiveLease const&) = delete("a lease is the one exclusive of its pool, and a copy is a second");
    ExclusiveLease&
    operator=(ExclusiveLease const&) = delete("a lease is the one exclusive of its pool, and a copy is a second");
    [[nodiscard]] ExclusiveLease(ExclusiveLease&&) noexcept = default;
    ExclusiveLease& operator=(ExclusiveLease&&) = delete("an assignment over a live lease would end it with no door");
    ~ExclusiveLease() = default;

    // True when the lease came out of that one pool and holds its Identity.
    // False for a lease that a move or a door emptied.
    // The check stands for fact 2 of foundation/Brand.h, because no type tells two runs of one site apart.
    [[nodiscard]] bool is_lease_of(SharedPermissionPool<Tag, Brand> const& pool) const noexcept {
        return identity_.names(pool.identity_);
    }

    // The exclusive token, lent for the call of a door that reads the proof,
    // such as the map door of fixy/os/OwnedMmap.h.  The lease keeps the
    // token, and no door consumes a token through a reference to const.  The
    // deleted twin refuses a reference into a temporary lease, which would
    // outlive the lease.
    [[nodiscard]] Permission<Tag, Brand> const& peek() const& noexcept { return exclusive_; }
    Permission<Tag, Brand> const& peek() const&& = delete("a reference into a temporary lease outlives the lease");

    // The token leaves its pool for good, such as when the region of the
    // pool becomes an owned region.  The pool then holds its exclusive-out
    // state to its end, so it lends no share again.  The Identity moves out
    // of the lease too, so the name of the caller holds none after the call,
    // also when a callee took the lease by reference.  No later deposit of
    // that name fits the pool.
    [[nodiscard]] Permission<Tag, Brand> leave_pool() && noexcept {
        ::foundation::core::UniqueIdentity const spent{std::move(identity_)};
        static_cast<void>(spent);
        return std::move(exclusive_);
    }
};

// A deposit took a lease that does not hold the Identity of the pool.  The
// body is in src/foundation/SharedPermission.cpp.
[[noreturn]] CRUCIBLE_COLD void shared_permission_pool_foreign_lease_abort_() noexcept;

// A lend found the share count at its maximum.  The body is in
// src/foundation/SharedPermission.cpp: it prints the text of the catalog
// tag SharedPermissionPoolSaturated, and only that file reads the tag.
[[noreturn]] CRUCIBLE_COLD void shared_permission_pool_saturated_abort_() noexcept;

// Each guard keeps a Ref of the state of its pool, and its destructor writes
// the pool's count.  A pool that ends while a guard lives would take that
// write into freed memory.  The rule view-escape refuses a guard used after
// the scope of its pool, but it does not follow a guard that a member door of
// a holder stores, and the holder can outlive the pool.  So the pool still
// refuses to end while a share is out.  The body is in
// src/foundation/SharedPermission.cpp.
[[noreturn]] CRUCIBLE_COLD void shared_permission_pool_outlived_abort_() noexcept;

// A claim of the exclusive of a pool at rest found a share or the lease out.
// The body is in src/foundation/SharedPermission.cpp.
[[noreturn]] CRUCIBLE_COLD void shared_permission_pool_not_at_rest_abort_() noexcept;

// The end of shared_permission_pool_not_at_rest_abort_, as a value of the
// type of the lease, for the early value of CRUCIBLE_LET_ELSE.
template <class Lease>
[[noreturn]] CRUCIBLE_COLD Lease refuse_not_at_rest_() noexcept {
    shared_permission_pool_not_at_rest_abort_();
}

// The context a pool operation runs in: one that admits the tag's row and
// holds Nondet.  A lend fails while the exclusive is out, and an upgrade
// fails while a share is out.  Another thread ends a share or deposits the
// exclusive at a time that the schedule decides, so two runs with the same
// inputs can get two outcomes.  So each lend and each upgrade takes a
// context, and no call with no context compiles.
template <typename Tag, typename CtxT>
concept PoolCtx = CtxAdmitsPermission<Tag, CtxT>
               && ::foundation::effects::CtxOwnsCapability<CtxT, ::foundation::effects::Effect::Nondet>;

// The pool carries the brand of the exclusive it was built from, so its
// shares are shares of that region and its upgrade hands that region
// back.  `SharedPermissionPool pool{std::move(exc)};` deduces both.  The
// pool cannot move, and its end is the named end of the parked exclusive
// (scope_end_door): the destructor refuses an end while a share is out, and
// then the end of the pool ends the parked exclusive.
template <typename Tag, typename Brand>
class[[= ::foundation::linear::scope_end_door{}]] SharedPermissionPool
    : public ::foundation::Pinned<SharedPermissionPool<Tag, Brand>>,
      private detail::SharedPoolState<Tag, Brand> {
public:
    using tag_type = Tag;
    using brand_type = Brand;

    static constexpr std::uint64_t EXCLUSIVE_OUT_BIT = std::uint64_t{1} << 63;
    static constexpr std::uint64_t COUNT_MASK = EXCLUSIVE_OUT_BIT - std::uint64_t{1};

    // Complexity: O(1), one atomic add for the Identity of the pool.  The
    // state starts at zero: no share and no lease is out.
    explicit SharedPermissionPool(Permission<Tag, Brand>&& exc) noexcept
        : identity_{::foundation::core::mint_identity()}, parked_{std::move(exc)} {}

    ~SharedPermissionPool() {
        if ((state_.load_acquire() & COUNT_MASK) != 0) [[unlikely]] {
            shared_permission_pool_outlived_abort_();
        }
    }

    // A share of the region, or no value while the exclusive is out.
    template <typename CtxT>
        requires PoolCtx<Tag, CtxT>
    [[nodiscard]] ::foundation::core::Option<SharedPermissionGuard<Tag, Brand>> lend(CtxT const&) noexcept {
        return lend_raw_();
    }

    // The mode transition has to be indivisible.  Reading a plain count
    // of zero and then taking the parked permission loses to a lend that
    // increments in between, leaving two holders of one region.  Folding
    // the count and the upgraded-out flag into one word makes the test
    // and the claim a single compare-exchange: a lend that was about to
    // succeed retries and then fails on the flag, and a lend that
    // already incremented makes this compare-exchange fail.  The exclusive
    // comes out as the lease of this pool (the lease).
    template <typename CtxT>
        requires PoolCtx<Tag, CtxT>
    [[nodiscard]] ::foundation::core::Option<ExclusiveLease<Tag, Brand>> try_upgrade(CtxT const&) noexcept {
        return try_upgrade_raw_();
    }

    // The lend and the upgrade with the bare tag of Nondet, for a door that
    // takes no context, as the pop of a merge does.  A tag whose row is empty
    // admits each context, so the tag of Nondet is all that a context gives
    // here.  If the tag gets a row, these forms stop compiling, and the door
    // takes a context.
    [[nodiscard]] ::foundation::core::Option<SharedPermissionGuard<Tag, Brand>>
    lend(::foundation::effects::cap::Nondet) noexcept
        requires(permission_row_empty(^^Tag))
    {
        return lend_raw_();
    }

    [[nodiscard]] ::foundation::core::Option<ExclusiveLease<Tag, Brand>>
    try_upgrade(::foundation::effects::cap::Nondet) noexcept
        requires(permission_row_empty(^^Tag))
    {
        return try_upgrade_raw_();
    }

    // The exclusive of a pool at rest, for an owner that ends with no
    // context, such as the destructor of a channel that drains its ring.  A
    // destructor takes no argument, so this door takes no context and no tag.
    // The caller holds the fact that no share and no lease is out: each
    // holder ended before the call, and its end happens before the call.  So
    // the outcome is certain in correct code, and the door reads no schedule.
    // A share or a lease out cannot occur in correct code, so the door ends
    // the process in each build, as the claim of a role of a channel does
    // (EndpointClaim::take of foundation/ChannelBinding.h).  A caller that
    // has a context, such as an explicit drain of a channel, takes the lease
    // of try_upgrade as its proof and does not call this door.  Only a tag
    // whose row is empty has the door, because no context admits a row here.
    [[nodiscard]] ExclusiveLease<Tag, Brand> claim_exclusive_at_rest() noexcept
        requires(permission_row_empty(^^Tag))
    {
        CRUCIBLE_LET_ELSE(claimed, try_upgrade_raw_(), refuse_not_at_rest_<ExclusiveLease<Tag, Brand>>());
        return claimed;
    }

    // The holder of the lease gives the exclusive back (the lease).  While
    // the exclusive is out, the state is the exclusive-out bit alone: a lend
    // fails on the bit, and no guard lives, because the upgrade found a count
    // of zero.  So no other thread writes the state or the parked permission
    // here.
    //
    // The deposit takes only a lease, so a token of a second root of one call
    // site has no door here.  Two roots of one site share a brand, so only the
    // Identity of the pool tells a lease of this pool from a lease of another
    // pool of the same type.  leave_pool moves the Identity out of the lease,
    // so the name of the caller holds none after the door.  A lease of another
    // pool, a lease that a move or an earlier door emptied, and a lease of an
    // ended pool cannot occur in correct code, so their deposit ends the
    // process.  The check ends the process in each build, also in a unit with
    // the ignore semantic, where a precondition is only an assumption.  It
    // comes before the write of the parked permission, so a refused deposit
    // writes nothing.
    //
    // A lease that names this pool is the one live lease of the pool: the
    // upgrade that gave it set the exclusive-out bit from a state of zero, and
    // the one Identity leaves the lease only at a deposit or at leave_pool.
    // So the state is the bit alone here, and a release store of zero clears
    // it.  The test builds hold that fact as an oracle.
    //
    // No postcondition: an upgrade on another thread can take the parked
    // permission before a witness reads it.
    void deposit_exclusive(ExclusiveLease<Tag, Brand>&& lease) noexcept {
        if (!lease.is_lease_of(*this)) [[unlikely]] {
            shared_permission_pool_foreign_lease_abort_();
        }
        if constexpr (::foundation::has_test_oracles) {
            CRUCIBLE_FATAL_INVARIANT(state_.load_acquire() == EXCLUSIVE_OUT_BIT);
        }
        // The token and the Identity leave the lease here, and the pool parks
        // the token again.
        parked_ = std::move(lease).leave_pool();
        // Release, so a later lend sees the freshly parked permission.
        state_.store_release(std::uint64_t{0});
    }

    [[nodiscard]] std::uint64_t outstanding() const noexcept { return state_.load_acquire() & COUNT_MASK; }

    [[nodiscard]] bool is_exclusive_out() const noexcept { return (state_.load_acquire() & EXCLUSIVE_OUT_BIT) != 0; }

private:
    [[nodiscard]] ::foundation::core::Option<SharedPermissionGuard<Tag, Brand>> lend_raw_() noexcept {
        using Lent = ::foundation::core::Option<SharedPermissionGuard<Tag, Brand>>;
        std::uint64_t observed = state_.load_acquire();
        for (;;) {
            if (observed & EXCLUSIVE_OUT_BIT) [[unlikely]] {
                return Lent{::foundation::core::none};
            }
            if ((observed & COUNT_MASK) == COUNT_MASK) [[unlikely]] {
                shared_permission_pool_saturated_abort_();
            }
            const std::uint64_t desired = observed + std::uint64_t{1};
            // Acquire-release, so this count update synchronizes with
            // the compare-exchange in try_upgrade.  A failed exchange reads
            // the state again.
            if (state_.cas_weak_acq_rel(observed, desired).is_ok()) {
                return Lent::some(SharedPermissionGuard<Tag, Brand>{*this});
            }
            observed = state_.load_acquire();
        }
    }

    // The claim door of the pool: it makes the exclusive token of the pool
    // with one compare-exchange.  The write of the parked permission after
    // the compare-exchange happens only on the thread that won it, and no
    // other thread writes the parked permission until that thread deposits
    // the lease.  A body that moves storage: the pool owns its parked token.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] ::foundation::core::Option<ExclusiveLease<Tag, Brand>>
        try_upgrade_raw_() noexcept {
        using Upgraded = ::foundation::core::Option<ExclusiveLease<Tag, Brand>>;
        if (state_.cas_acq_rel(std::uint64_t{0}, EXCLUSIVE_OUT_BIT).is_err()) {
            return Upgraded{::foundation::core::none};
        }
        // The token is parked whenever the exclusive-out bit is clear, and
        // the exchange above just moved that bit from clear to set, so the
        // token moves out to the lease here.  A token is an empty class, so
        // the move writes no byte.  The token goes through a local, because
        // the lease reads the pool too.
        Permission<Tag, Brand> exclusive = std::move(parked_);
        return Upgraded::some(ExclusiveLease<Tag, Brand>{std::move(exclusive), *this});
    }

    friend class SharedPermissionGuard<Tag, Brand>;
    friend class ExclusiveLease<Tag, Brand>;

    // The count of the shares and the exclusive-out bit, on the first line of
    // the pool (detail::SharedPoolState).
    using detail::SharedPoolState<Tag, Brand>::state_;

    // The Identity of this pool, which its lease holds while it is out.  It
    // shares the second cache line with the parked permission, and the state
    // keeps the first line, so the pool keeps its size.  The base of the state
    // has padding at its end, so the alignment keeps the Identity out of it.
    alignas(64)::foundation::core::Identity identity_;

    // The exclusive token of the region while no lease is out.  The
    // exclusive-out bit of state_ is the one statement of where the token
    // is: while the bit is set, the lease holds the token, and this member
    // is the source of that move.  A token keeps no record of a move, so the
    // member needs no byte of its own.
    [[no_unique_address]] Permission<Tag, Brand> parked_;
};

template <typename Tag, typename Brand>
SharedPermissionPool(Permission<Tag, Brand>&&) -> SharedPermissionPool<Tag, Brand>;

// Acquire-release, so the compare-exchange in try_upgrade observes this
// decrement.  A guard that a move emptied gives nothing back.
template <typename Tag, typename Brand>
inline SharedPermissionGuard<Tag, Brand>::~SharedPermissionGuard() {
    pool_state_.match(
        [](StateRef state) noexcept { static_cast<void>((*state).state_.fetch_sub_acq_rel(std::uint64_t{1})); },
        [] noexcept {});
}

// Converts an exclusive permission into an untracked share.  With no
// pool involved nothing counts the copies, so the exclusive can never be
// recovered.  This fits a one-shot share to a task that cannot outlive
// the caller.
template <typename... Args>
    requires PermissionShareArgs<Args...>
[[nodiscard]] constexpr SharedPermission<detail::perm_tag_t<Args...[sizeof...(Args) - 1]>,
                                         detail::perm_brand_t<Args... [sizeof...(Args) - 1]>>
mint_permission_share(Args&&...) noexcept {
    using Tag = detail::perm_tag_t<Args...[sizeof...(Args) - 1]>;
    using Brand = detail::perm_brand_t<Args...[sizeof...(Args) - 1]>;
    // With a context, the fit concept proves the row of the tag.  Without
    // one, the facts read the row one time.
    constexpr detail::rows_facts facts =
        detail::leading_ctx_count({^^Args...}) == 0 ? detail::rows_facts_of({^^Tag}) : detail::rows_facts_of({});
    if constexpr (!facts.declared) {
        static_assert(has_permission_row(^^Tag), "mint_permission_share: the tag declares no effect row.  Declare an "
                                                 "edge in foundation::permissions::permission_rows or a "
                                                 "permission_row member on the tag.");
    } else if constexpr (!facts.empty) {
        static_assert(!has_permission_row(^^Tag) || detail::leading_ctx_count({^^Args...}) != 0
                          || permission_row_empty(^^Tag),
                      "mint_permission_share(Permission<Tag>&&) without Ctx is only "
                      "valid for permission_row<Tag> == Row<>.  Effectful permission tags "
                      "must use mint_permission_share(ctx, Permission<Tag>&&).");
    }
    return SharedPermission<Tag, Brand>{};
}

// Runs the body under a lent share.  A body that returns a value comes
// back in an optional, empty when the lend failed.  A separate
// declaration serves a void-returning body, because there is no
// optional<void> to carry the lend-failed case: the bool says whether
// the body ran, and that declaration carries no [[nodiscard]], as its
// two predecessors did not.  The call leads with a context, the pool is
// next, and the body is last.  One shared body serves both.
//
// The door calls the body, and a call is no consume, so the body holds no
// linear value by value.  The body gets the share by value for the time of
// the call, so it stores no borrow outside the call (FrameGates of
// foundation/core/DoorGates.h).  A deleted twin gives the reason of each
// refusal.

namespace detail {
    // True when the argument list is a context, a pool as an lvalue, and a
    // body that takes a share of the pool, and the context fits the lend of
    // the pool (PoolCtx).  The test is a function that is not a template, so
    // no translation unit can specialize it to lend from a class that is no
    // pool.  Its lists are std::vector copies.  A ReflectionList here costs
    // each includer about 16 M instructions, and std::meta::substitute
    // takes no ReflectionList.
    [[nodiscard]] consteval bool with_shared_read_shaped(std::initializer_list<std::meta::info> arguments) {
        const std::vector<std::meta::info> args(arguments);
        const std::size_t n_ctx = leading_ctx_count(arguments);
        if (n_ctx != 1 || args.size() != n_ctx + 2) return false;
        const std::meta::info pool = std::meta::dealias(std::meta::remove_cvref(args[n_ctx]));
        if (!std::meta::has_template_arguments(pool) || std::meta::template_of(pool) != ^^SharedPermissionPool) {
            return false;
        }
        if (!std::meta::is_lvalue_reference_type(args[n_ctx])) return false;
        const std::vector<std::meta::info> pool_arguments = std::meta::template_arguments_of(pool);
        const std::meta::info token = std::meta::substitute(^^SharedPermission, pool_arguments);
        if (!std::meta::is_invocable_type(args[n_ctx + 1], {token})) return false;
        return std::meta::extract<bool>(
            std::meta::substitute(^^PoolCtx, {pool_arguments[0], std::meta::remove_cvref(args[0])}));
    }

    template <typename... Args>
    using shared_read_pool_t = std::remove_cvref_t<Args...[sizeof...(Args) - 2]>;

    template <typename... Args>
    using shared_read_token_t = SharedPermission<typename shared_read_pool_t<Args...>::tag_type,
                                                 typename shared_read_pool_t<Args...>::brand_type>;

    // The body of a shared read: the last argument.
    template <typename... Args>
    using shared_read_body_t = Args...[sizeof...(Args) - 1];

    template <typename... Args>
    using shared_read_result_t = std::invoke_result_t<shared_read_body_t<Args...>, shared_read_token_t<Args...>>;

    template <typename... Args>
    inline constexpr bool shared_read_nothrow_v =
        std::is_nothrow_invocable_v<shared_read_body_t<Args...>, shared_read_token_t<Args...>>;

    // The answer of a shared read that got no share: false for a body that
    // gives void, and the empty Option for each other body.
    template <typename Result>
    [[nodiscard]] constexpr auto unlent_shared_read_() noexcept {
        if constexpr (std::is_void_v<Result>) {
            return false;
        } else {
            return ::foundation::core::Option<Result>{::foundation::core::none};
        }
    }

    template <typename... Args>
    auto with_shared_read_(Args && ... args) noexcept(shared_read_nothrow_v<Args...>) {
        using Pool = shared_read_pool_t<Args...>;
        using Body = shared_read_body_t<Args...>;
        using Result = shared_read_result_t<Args...>;
        auto forwarded = std::forward_as_tuple(std::forward<Args>(args)...);
        Pool& pool = std::get<sizeof...(Args) - 2>(forwarded);
        Body&& body = std::get<sizeof...(Args) - 1>(std::move(forwarded));
        CRUCIBLE_LET_ELSE(lent, pool.lend(std::get<0>(forwarded)), unlent_shared_read_<Result>());
        // The guard of the lent share moves to a local, which lives until the
        // return.  The body runs in this frame, so no closure captures it.
        SharedPermissionGuard<typename Pool::tag_type, typename Pool::brand_type> const guard = std::move(lent);
        if constexpr (std::is_void_v<Result>) {
            ::foundation::linear::call_lent(std::forward<Body>(body), guard.token());
            return true;
        } else {
            return ::foundation::core::Option<Result>::some(
                ::foundation::linear::call_lent(std::forward<Body>(body), guard.token()));
        }
    }

}  // namespace detail

template <typename... Args>
concept WithSharedReadArgs = detail::with_shared_read_shaped({^^Args...});

template <typename... Args>
    requires ::foundation::core::FrameGates<detail::shared_read_body_t<Args...>> && WithSharedReadArgs<Args...>
          && (!std::is_void_v<detail::shared_read_result_t<Args...>>)
[[nodiscard]] ::foundation::core::Option<detail::shared_read_result_t<Args...>>
with_shared_read(Args&&... args) noexcept(detail::shared_read_nothrow_v<Args...>) {
    return detail::with_shared_read_(std::forward<Args>(args)...);
}

template <typename... Args>
    requires ::foundation::core::FrameGates<detail::shared_read_body_t<Args...>> && WithSharedReadArgs<Args...>
          && std::is_void_v<detail::shared_read_result_t<Args...>>
bool with_shared_read(Args&&... args) noexcept(detail::shared_read_nothrow_v<Args...>) {
    return detail::with_shared_read_(std::forward<Args>(args)...);
}

// A body that holds a linear value by value binds to this twin, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <typename... Args>
    requires ::foundation::core::LinearBody<detail::shared_read_body_t<Args...>> && WithSharedReadArgs<Args...>
void with_shared_read(Args&&... args) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that stores a borrow outside the call binds to this twin, so the
// refusal gives its reason (StoringBody of foundation/core/DoorGates.h).
template <typename... Args>
    requires ::foundation::core::StoringBody<detail::shared_read_body_t<Args...>> && WithSharedReadArgs<Args...>
void with_shared_read(Args&&... args) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// The row-hash identities of the guard, the pool and the lease.  The identity
// of the exclusive token is in foundation/permissions/Permission.h.
namespace row_discipline {
struct shared_guard;
struct shared_pool;
struct exclusive_lease;
}  // namespace row_discipline

}  // namespace foundation::permissions

// The tag is the region an instance owns, so it stays out of the hash.
// What the tag implies does fold: a share over a region whose row names IO
// is a different claim from a share over a pure region.
namespace foundation::diag {

// A share grades on the order dual of the fractional lattice, and its
// published value type is its tag, a bare type that contributes zero.
// Through the published shape alone, a share over an IO region and a
// share over a pure region were one claim.  This specialization keeps the
// graded fold and takes the tag's row as the payload, as the three
// carriers below do.
template <typename Tag, typename Brand>
struct row_hash_contribution<::foundation::permissions::SharedPermission<Tag, Brand>> {
    using share_type = ::foundation::permissions::SharedPermission<Tag, Brand>;
    static constexpr std::uint64_t value =
        graded_row_hash_v<share_type::modality, typename share_type::lattice_type,
                          ::foundation::permissions::detail::row_payload_of_tag_t<Tag>>;
};

template <typename Tag, typename Brand>
struct row_hash_contribution<::foundation::permissions::SharedPermissionGuard<Tag, Brand>> {
    static constexpr std::uint64_t value =
        discipline_row_hash_v<::foundation::permissions::row_discipline::shared_guard,
                              ::foundation::permissions::detail::row_payload_of_tag_t<Tag>>;
};

template <typename Tag, typename Brand>
struct row_hash_contribution<::foundation::permissions::SharedPermissionPool<Tag, Brand>> {
    static constexpr std::uint64_t value =
        discipline_row_hash_v<::foundation::permissions::row_discipline::shared_pool,
                              ::foundation::permissions::detail::row_payload_of_tag_t<Tag>>;
};

template <typename Tag, typename Brand>
struct row_hash_contribution<::foundation::permissions::ExclusiveLease<Tag, Brand>> {
    static constexpr std::uint64_t value =
        discipline_row_hash_v<::foundation::permissions::row_discipline::exclusive_lease,
                              ::foundation::permissions::detail::row_payload_of_tag_t<Tag>>;
};

}  // namespace foundation::diag
