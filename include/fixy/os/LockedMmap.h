#pragma once

// A mapping and the lock of its readers in one object:
// LockedMmap<Tag, Prot, Share, Brand>.
//
// An advice that discards pages makes each read of them give zeros, so it
// must not run while a reader reads the region.  The proof that no reader
// reads is the exclusive of the pool of the region, and a proof of another
// mapping proves nothing.  A brand names a mint site and not one object (fact
// 2 of foundation/Brand.h), so no type tells two mappings of one site apart.
// This object holds the mapping and its pool together, so the advice takes no
// proof from outside: it asks its own pool.
//
//   locked->with_read(ctx, body)    a share of the pool for the time of body,
//                                   which gets the region as const
//   locked->with_write(ctx, body)   the lease of the exclusive for the time of
//                                   body, which gets the region
//   locked->advise_release_aware<Advice>(ctx)
//                                   takes the exclusive, discards the pages,
//                                   and gives the exclusive back.  A share or
//                                   a lease that is out gives ReadersLive
//   locked->end_lock(ctx)           takes the exclusive for good, and gives the
//                                   mapping and the exclusive out.  A share or
//                                   a lease that is out gives ReadersLive
//
// with_read and with_write are the doors of SharedLocked
// (fixy/os/SharedLocked.h), with their gates: the result of a body holds no
// borrow, and a door never waits.  A body gets a LockedRegion, which gives the
// views of the pages and the advices that discard no page.  The region of a
// write body also sets the memory policy of the pages.
//
// A mint maps the pages into the object, so no code has the mapping before
// the lock.  A LockedRegion does not move and takes no assignment, so no body
// moves the mapping out, and no body puts a mapping that it already has, with
// the Views that it took of it, into the lock.  So no View of the pages is
// older than the lock.  A body can store a View in an object outside through a
// capture in a type that names no brand, as with each body of SharedLocked.
//
// The mapping leaves the object only at end_lock.  A lock that ended gives no
// value for ever: with_read and with_write run no body, and a discard and a
// second end give ReadersLive.  The object lives on until the owner of its Box
// ends it, because another thread can hold a reference to it.  The mapping
// that comes out is a plain OwnedMmap: no door discards its pages, and no door
// puts it into a lock.  It can go to the owner of a NUMA placement
// (fixy/os/NumaPlacement.h) or to the release of OwnedMmap.  The exclusive that
// comes out can mint a new LockedMmap.
//
// The three mints map a file of a Handle, no file, and a descriptor that a C
// library opened.
//
// Test of a foreign object
//   Some objects insert their pages at the map and have no fault door in the
//   kernel, such as the map of a BPF object and the ring of io_uring.  A discard
//   of such a mapping succeeds, a page that it drops does not come back, and
//   the next read ends the process with SIGBUS.  So the mint of a descriptor of
//   a C library tests the object before any body exists.  It maps the object a
//   second time, discards that map, and asks the kernel to load its first page
//   and its last page again, which raises no signal (MADV_POPULATE_READ).  The
//   test reads no byte, and the mapping of the lock keeps its pages.  A kernel
//   that has no such advice refuses each object.  A refusal names its cause
//   (ForeignMapFault) and gives the mapping and the exclusive back.
//   What stays the promise of the caller:
//   - A page between the first and the last that the object cannot load
//   - An object that gets shorter later.  Memory with a seal cannot, and the
//     atom faults_on_truncate states the risk
//   The mint of a file of a Handle makes no test.  A shared map takes sealed
//   memory or the atom faults_on_truncate, and a private map of a regular file
//   takes the atom unchanged_file.  A Handle of the kind File is a
//   regular file, because its open read the type (the opened descriptor of
//   fixy/os/Fd.h), and no door maps a character device.  The page cache holds
//   the pages of a regular file of a disk or of a tmpfs, so a page that a
//   discard drops comes back.  A regular file of a file system of the kernel
//   can have a map of its own.  A map of fixed frames, such as the map of
//   /sys/kernel/btf/vmlinux, refuses the discard with einval.  A map that
//   inserts its pages, such as the map of the file kcov of debugfs, which only
//   root opens, loses them at a discard.  No door tells such a file from each
//   other regular file, so the mint of it stays a promise of the caller.
//
// The object is pinned, and a map can fail, so a mint gives a Box of the
// object, which is one allocation on a cold door.  A map that fails gives the
// exclusive back (MapRefusal and ForeignMapRefusal).

#include <fixy/Qtt.h>
#include <fixy/os/Fd.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Handle.h>
#include <fixy/os/Mmap.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/OwnedMmap.h>
#include <fixy/os/SharedLocked.h>
#include <foundation/Brand.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/SharedPermission.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy {

template <typename Tag, typename Prot, typename Share, ::foundation::brand::IsFreshBrand Brand>
class LockedMmap;

}  // namespace fixy

namespace fixy::mmap {

// A share of the pool or the lease of its exclusive is out, so a thread can
// read the pages.  The exclusive of a lock that ended is out for good.
struct ReadersLive final {
    [[nodiscard]] friend constexpr bool operator==(ReadersLive, ReadersLive) noexcept = default;
};

// Why a release-aware advice discarded no page: a reader or a writer is in
// the region, or the kernel refused the advice.
using ReleaseRefusal = ::foundation::core::OneOf<ReadersLive, ::foundation::os::Errno>;

// Why the mint of a file in a LockedMmap gave no object.
enum class LockedMapFault : std::uint8_t {
    // The kernel refused the map, or the read of the type of the file system.
    map_refused,
    // The file is on hugetlbfs, and the discard of a page of it can lose the
    // page (the locked map of huge pages).  The error is einval.
    huge_page_file,
};

// A map that failed: the cause, the error, and the exclusive that the mint
// took.  The caller takes the exclusive back, so a failed map loses no token.
template <typename Tag, typename Brand>
class [[nodiscard]] MapRefusal final {
    LockedMapFault cause_;
    ::foundation::os::Errno error_;
    [[no_unique_address]] ::foundation::permissions::Permission<Tag, Brand> exclusive_;

public:
    MapRefusal(LockedMapFault cause, ::foundation::os::Errno error,
               ::foundation::permissions::Permission<Tag, Brand>&& exclusive) noexcept
        : cause_{cause}, error_{error}, exclusive_{std::move(exclusive)} {}

    [[nodiscard]] LockedMapFault cause() const noexcept { return cause_; }

    [[nodiscard]] ::foundation::os::Errno error() const noexcept { return error_; }

    [[nodiscard]] ::foundation::permissions::Permission<Tag, Brand> take_exclusive() && noexcept {
        return std::move(exclusive_);
    }
};

// A descriptor of a C library that has no locked mapping: the cause, the error
// of the kernel, the mapping when the kernel gave one, and the exclusive that
// the mint took (the test of a foreign object).  The mapping is a plain
// OwnedMmap, which no door discards, so it keeps its pages.
template <typename Tag, typename Prot, typename Share, typename Brand>
class [[nodiscard]] ForeignMapRefusal final {
public:
    using mapping_type = OwnedMmap<Tag, Prot, Share, Brand>;
    using parts_type = ::foundation::core::Record<::foundation::core::Option<Linear<mapping_type>>,
                                                  ::foundation::permissions::Permission<Tag, Brand>>;

private:
    ForeignMapFault cause_;
    ::foundation::os::Errno error_;
    ::foundation::core::Option<Linear<mapping_type>> mapping_;
    [[no_unique_address]] ::foundation::permissions::Permission<Tag, Brand> exclusive_;

public:
    ForeignMapRefusal(ForeignMapFault cause, ::foundation::os::Errno error,
                      ::foundation::core::Option<Linear<mapping_type>>&& mapping,
                      ::foundation::permissions::Permission<Tag, Brand>&& exclusive) noexcept
        : cause_{cause}, error_{error}, mapping_{std::move(mapping)}, exclusive_{std::move(exclusive)} {}

    [[nodiscard]] ForeignMapFault cause() const noexcept { return cause_; }

    [[nodiscard]] ::foundation::os::Errno error() const noexcept { return error_; }

    // The mapping, or none when the kernel refused the map, and the exclusive.
    [[nodiscard]] parts_type parts() && noexcept { return parts_type{std::move(mapping_), std::move(exclusive_)}; }
};

// The gate of the advice that discards pages.  The advice gives the rows of
// the system call, and the pool gives the row of the upgrade (PoolCtx).
template <typename Ctx, typename Advice, typename Tag>
concept CtxFitsReleaseAwareAdvise =
    CtxAdmitsAdvise<Ctx> && DiscardsPages<Advice> && ::foundation::permissions::PoolCtx<Tag, Ctx>
    && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::madvise, Ctx>;

// The gate of the memory policy of a region: the rows of mbind(2), and an
// anonymous mapping, because the kernel keeps a policy for no other range
// (fixy/os/NumaPlacement.h).
template <typename Ctx, typename Share>
concept CtxFitsRegionPolicy = ::fixy::numa::CtxFitsNumaBind<Ctx> && std::is_same_v<Share, share::Anonymous>;

class LockedMmapDoor;

// The key of the constructor of a LockedMmap and of its region.  The door of
// the mints is its one friend, so each LockedMmap holds a mapping that its
// mint made.
class [[nodiscard]] LockedMmapKey final {
    friend class LockedMmapDoor;

    constexpr LockedMmapKey() noexcept {}
    constexpr LockedMmapKey(LockedMmapKey const&) noexcept {}

public:
    LockedMmapKey& operator=(LockedMmapKey const&) = delete("a key of a LockedMmap lives for one construction");
};

// The mapping inside a LockedMmap.  It does not move and takes no assignment,
// and it gives no reference to the mapping, so the mapping of a live lock is
// the one that its mint made.  The views have the gates and the checks of the
// views of OwnedMmap: a const region gives only a View of const elements, and a
// mapping of share::Shared gives a SharedView.  Each View borrows the pages and
// lives for the body that gets the region.  The offset of a view is in bytes
// from the start of the mapping.
template <typename Tag, typename Prot, typename Share, ::foundation::brand::IsFreshBrand Brand>
class [[nodiscard]] LockedRegion final : public ::foundation::Pinned<LockedRegion<Tag, Prot, Share, Brand>> {
    using Mapping = OwnedMmap<Tag, Prot, Share, Brand>;

    Mapping mapping_;

    friend class ::fixy::LockedMmap<Tag, Prot, Share, Brand>;

public:
    // Only the mints hold the key.
    explicit LockedRegion(LockedMmapKey const& /*key*/, Mapping&& mapping) noexcept : mapping_{std::move(mapping)} {}

    [[nodiscard]] ::foundation::core::ByteCount size() const noexcept {
        return ::foundation::core::ByteCount{mapping_.size()};
    }

    // An advice that discards no page (fixy::mmap::advise).
    template <typename Advice, ::foundation::effects::IsCtx Ctx>
        requires CtxFitsSafeAdvise<Ctx, Advice>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    advise(Ctx const& ctx) const noexcept {
        return ::fixy::mmap::advise<Advice>(ctx, mapping_);
    }

    // Sets the memory policy Policy over nodes for the pages, and moves the
    // pages that the region holds to the nodes of the policy.  The refusals
    // are those of fixy::numa::mint_numa_policy.  The kernel keeps the policy
    // over a discard.  A read body gets a const region, so no reader moves the
    // pages of the other readers.
    //
    // The call gives no proof of the policy, and it makes no claim false.  A
    // NumaPlacement and a NumaPolicyPlacement own the mapping of their claim,
    // and no door puts an existing mapping into a LockedMmap.  A mapping goes to
    // a placement only after end_lock, and then no body gets its region.  So no
    // placement states a claim about the pages that this call moves.
    template <NumaPolicy Policy, ::foundation::effects::IsCtx Ctx>
        requires CtxFitsRegionPolicy<Ctx, Share>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    set_memory_policy(Ctx const& ctx, NumaNodeMask const& nodes) & noexcept {
        return ::fixy::detail::set_range_policy_<Policy>(
            ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::mbind>(ctx), mapping_.data(), mapping_.size(),
            nodes);
    }

    template <typename T>
        requires MappingViewOf<Prot, Share, T>
    [[nodiscard]] ::foundation::core::Option<mapping_view_t<Share, T>> view() & noexcept {
        return mapping_.template view<T>();
    }

    template <typename T>
        requires MappingViewOf<Prot, Share, T> && std::is_const_v<T>
    [[nodiscard]] ::foundation::core::Option<mapping_view_t<Share, T>> view() const& noexcept {
        return mapping_.template view<T>();
    }

    template <typename T>
        requires MappingViewOf<Prot, Share, T>
    [[nodiscard]] ::foundation::core::Option<mapping_view_t<Share, T>>
    view_at(::foundation::core::ByteCount offset, ::foundation::core::ElementCount count) & noexcept {
        return mapping_.template view_at<T>(offset.raw(), count.raw());
    }

    template <typename T>
        requires MappingViewOf<Prot, Share, T> && std::is_const_v<T>
    [[nodiscard]] ::foundation::core::Option<mapping_view_t<Share, T>>
    view_at(::foundation::core::ByteCount offset, ::foundation::core::ElementCount count) const& noexcept {
        return mapping_.template view_at<T>(offset.raw(), count.raw());
    }

    template <typename T, std::size_t Count>
        requires MappingViewOf<Prot, Share, T> && (Count != ::foundation::core::dynamic_extent)
              && ::foundation::core::ViewExtent<T, Count>
    [[nodiscard]] ::foundation::core::Option<mapping_view_t<Share, T, Count>>
    view_at(::foundation::core::ByteCount offset) & noexcept {
        return mapping_.template view_at<T, Count>(offset.raw());
    }

    template <typename T, std::size_t Count>
        requires MappingViewOf<Prot, Share, T> && std::is_const_v<T> && (Count != ::foundation::core::dynamic_extent)
              && ::foundation::core::ViewExtent<T, Count>
    [[nodiscard]] ::foundation::core::Option<mapping_view_t<Share, T, Count>>
    view_at(::foundation::core::ByteCount offset) const& noexcept {
        return mapping_.template view_at<T, Count>(offset.raw());
    }

    // Gives the mapping up at the end of its lock.  Only the lock of this
    // region builds the key, so no body takes the mapping.
    [[nodiscard]] Linear<Mapping> leave_lock(SharedLockEndKey<LockedRegion> const& /*key*/) noexcept {
        return mint_linear<Mapping>(std::move(mapping_));
    }
};

}  // namespace fixy::mmap

namespace fixy {

template <typename Tag, typename Prot, typename Share, ::foundation::brand::IsFreshBrand Brand>
class [[nodiscard]] LockedMmap final : private SharedLocked<mmap::LockedRegion<Tag, Prot, Share, Brand>, Tag, Brand> {
    using Lock = SharedLocked<mmap::LockedRegion<Tag, Prot, Share, Brand>, Tag, Brand>;

public:
    using mapping_type = OwnedMmap<Tag, Prot, Share, Brand>;
    using region_type = mmap::LockedRegion<Tag, Prot, Share, Brand>;
    using tag_type = Tag;
    using prot_type = Prot;
    using share_type = Share;
    using brand_type = Brand;

    // Only the mints hold the key.
    LockedMmap(mmap::LockedMmapKey const& key, ::foundation::permissions::Permission<Tag, Brand>&& exclusive,
               mapping_type&& mapping) noexcept
        : Lock{std::move(exclusive), key, std::move(mapping)} {}

    using Lock::with_read;
    using Lock::with_write;

    // Discards the pages of the mapping under the exclusive of its own pool,
    // and gives the exclusive back.  ReadersLive for a share or a lease that
    // is out, and then no call of the kernel.  The Errno of the kernel for an
    // advice that it refused.  Complexity: one compare-exchange and one system
    // call.
    template <typename Advice, ::foundation::effects::IsCtx Ctx>
        requires mmap::CtxFitsReleaseAwareAdvise<Ctx, Advice, Tag>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, mmap::ReleaseRefusal>
    advise_release_aware(Ctx const& ctx) noexcept {
        using Discarded = ::foundation::core::Result<::foundation::core::Unit, mmap::ReleaseRefusal>;
        mmap::detail::AdviseKey const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::madvise>(ctx);
        auto advised = this->with_write(ctx, [key](region_type& region) noexcept {
            return mmap::detail::advise_region_(key, region.mapping_.data(), region.mapping_.size(),
                                                mmap::advice_value_of(^^Advice));
        });
        return std::move(advised).match(
            [](::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> result) noexcept
                -> Discarded {
                return std::move(result).map_err(
                    [](::foundation::os::Errno error) noexcept { return mmap::ReleaseRefusal{error}; });
            },
            []() noexcept -> Discarded { return ::foundation::core::err(mmap::ReleaseRefusal{mmap::ReadersLive{}}); });
    }

    // What leaves the object when its lock ends: the mapping, and the
    // exclusive of its pool.
    using ended_type =
        ::foundation::core::Record<Linear<mapping_type>, ::foundation::permissions::Permission<Tag, Brand>>;

    // Ends the lock under the exclusive of its own pool, and gives the mapping
    // and the exclusive out.  The lock gives no value for ever after that.
    // ReadersLive for a share or a lease that is out, and then the lock goes
    // on.  Complexity: one compare-exchange.
    template <::foundation::effects::IsCtx Ctx>
        requires ::foundation::permissions::PoolCtx<Tag, Ctx>
    [[nodiscard]] ::foundation::core::Result<ended_type, mmap::ReadersLive> end_lock(Ctx const& ctx) noexcept {
        return Lock::end_lock(ctx).ok_or(mmap::ReadersLive{});
    }
};

namespace mmap {

// The object of a mint over the pack of its atoms.
template <typename Tag, typename Brand, typename... Atoms>
using locked_mmap_of_t = LockedMmap<Tag, detail::prot_of_t<Atoms...>, detail::primary_share_of_t<Atoms...>, Brand>;

// The result of a mint: the Box of the object, or the refusal of the map.
template <typename Tag, typename Brand, typename... Atoms>
using LockedMint =
    ::foundation::core::Result<::foundation::core::Box<locked_mmap_of_t<Tag, Brand, Atoms...>>, MapRefusal<Tag, Brand>>;

// The result of the mint of a descriptor of a C library: the Box of the object,
// or the refusal with the mapping and the exclusive.
template <typename Tag, typename Brand, typename... Atoms>
using LockedForeignMint = ::foundation::core::Result<
    ::foundation::core::Box<locked_mmap_of_t<Tag, Brand, Atoms...>>,
    ForeignMapRefusal<Tag, detail::prot_of_t<Atoms...>, detail::primary_share_of_t<Atoms...>, Brand>>;

// Locked map of huge pages
//   A LockedMmap holds no page of hugetlb.  Each locked mint refuses the share
//   HugeTLB in its pack (LockHoldsNoHugePages), and the file mint and the
//   foreign mint refuse a descriptor of a file on hugetlbfs at run time.
//
//   The discard of a page of hugetlb can lose the page.  From Linux 5.18
//   (commit 90e7e7f5ef3f, "mm: enable MADV_DONTNEED for hugetlb mappings") the
//   kernel discards a page of hugetlb, also in a map with VM_LOCKED, because
//   it checks VM_LOCKED only for a map that is not hugetlb.  The free page goes
//   back to the pool without the reserve of its map.  Another map can take the
//   page, and the next read of the first map then raises SIGBUS.  Linux 6.9
//   (commit df7a6d1f6405, "mm/hugetlb: restore the reservation if needed")
//   restores the reserve only when the pool has no surplus page, and only for
//   a private anonymous page.  So on 7.2 the fault stays possible whenever the
//   pool holds surplus pages, and no floor of the kernel closes it.
//
//   A probe on Linux 7.2.15 measured three facts:
//   - Private map: with vm.nr_hugepages=0 and vm.nr_overcommit_hugepages=1,
//     the discard frees the one surplus page.  A second private map takes it,
//     and the next read of the first map ends the process with SIGBUS.  With
//     vm.nr_hugepages=1 and no surplus, the kernel keeps the reserve, and the
//     second map is refused.
//   - Shared map: the discard unmaps the page, but it frees no frame, because
//     the page stays in the page cache of the file.  The map reads its old
//     byte again in each pool.  A release door on such a lock would claim
//     memory that it does not free.
//   - MAP_LOCKED does nothing on a map of hugetlb.  mlock_fixup of
//     mm/mlock.c skips each hugetlb VMA, so the map never gets VM_LOCKED, and
//     a locked map of hugetlb was never locked.
//
//   The lock adds little to a map of hugetlb.  The kernel never swaps or
//   reclaims a page of hugetlb, so an OwnedMmap with HugeTLB and Populate keeps
//   the same pages, and it has no door that discards them.
//
//   A file of hugetlbfs reaches a map of hugetlb with no HugeTLB in the pack:
//   a memory file of MFD_HUGETLB as a ForeignDescriptor, or a Handle of a file
//   on a mount of hugetlbfs.  A descriptor is data from outside, so the mint
//   reads the type of its file system one time, with fstatfs, before the map.
//   The read needs no page of the pool.  A file of hugetlbfs gives the cause
//   huge_page_file with einval, and the mint gives the exclusive back.
template <typename... Atoms>
concept LockHoldsNoHugePages =
    (!std::is_same_v<std::remove_cvref_t<Atoms>, ::fixy::atom::mmap::with_share<share::HugeTLB>> && ...);

// A LockedMmap holds no share Locked (MAP_LOCKED).  The kernel makes such a
// map VM_LOCKED, and it refuses MADV_DONTNEED on a VM_LOCKED map that is not
// hugetlb (mm/madvise.c).  So each advise_release_aware of the lock would
// give einval, and no release would drop a page.  A mapping that keeps its
// pages in memory and never drops them is an OwnedMmap with Locked.
template <typename... Atoms>
concept LockHoldsNoLockedShare =
    (!std::is_same_v<std::remove_cvref_t<Atoms>, ::fixy::atom::mmap::with_share<share::Locked>> && ...);

// The gates of the three mints: the gate of the map, no page of hugetlb, no
// share Locked, and the allocation capability of the Box.  The file mint and the foreign mint
// also read the type of the file system of the descriptor.  The map of a
// descriptor of a C library has the gate of the pack, its region is neither
// anonymous nor frozen, and a private map takes the licence unchanged_file
// (CtxFitsForeignRegionMap of fixy/os/OwnedMmap.h).
template <typename Ctx, typename Marker, typename Kind, ::fixy::os::RightSet Held, typename... Atoms>
concept CtxFitsLockedFileMint = CtxFitsFileMmapMint<Ctx, Kind, Held, Atoms...> && LockHoldsNoHugePages<Atoms...>
                             && LockHoldsNoLockedShare<Atoms...> && ::foundation::core::AllocationCapability<Marker>
                             && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::fstatfs, Ctx>;

template <typename Ctx, typename Marker, typename... Atoms>
concept CtxFitsLockedAnonMint = CtxFitsAnonMmapMint<Ctx, Atoms...> && LockHoldsNoHugePages<Atoms...>
                             && LockHoldsNoLockedShare<Atoms...> && ::foundation::core::AllocationCapability<Marker>;

template <typename Ctx, typename Marker, typename... Atoms>
concept CtxFitsLockedForeignMint =
    CtxFitsMmapMint<Ctx, Atoms...> && !detail::pack_has_anonymous_v<Atoms...>
    && !std::is_same_v<detail::primary_share_of_t<Atoms...>, share::Frozen>
    && PrivateForeignMapIsLicensed<detail::primary_share_of_t<Atoms...>, std::remove_cvref_t<Atoms>...>
    && LockHoldsNoHugePages<Atoms...> && LockHoldsNoLockedShare<Atoms...>
    && ::foundation::core::AllocationCapability<Marker>
    && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::madvise, Ctx>
    && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::munmap, Ctx>
    && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::fstatfs, Ctx>;

template <typename... Atoms, ::foundation::effects::IsCtx Ctx, typename Marker, typename Tag,
          ::foundation::brand::IsFreshBrand Brand, class Kind, ::fixy::os::RightSet Rights>
    requires CtxFitsLockedFileMint<Ctx, Marker, Kind, Rights, Atoms...>
[[nodiscard]] auto mint_locked_mmap(Ctx const& ctx, Marker allocation,
                                    ::foundation::permissions::Permission<Tag, Brand>&& exclusive,
                                    ::fixy::os::HandleRef<Kind, Rights> file, ::foundation::core::ByteCount length,
                                    ::fixy::fs::FileOffset offset = ::fixy::fs::FileOffset{0}) noexcept
    -> LockedMint<Tag, Brand, Atoms...>;

template <typename... Atoms, ::foundation::effects::IsCtx Ctx, typename Marker, typename Tag,
          ::foundation::brand::IsFreshBrand Brand>
    requires CtxFitsLockedAnonMint<Ctx, Marker, Atoms...>
[[nodiscard]] auto mint_locked_mmap_anon(Ctx const& ctx, Marker allocation,
                                         ::foundation::permissions::Permission<Tag, Brand>&& exclusive,
                                         ::foundation::core::ByteCount length) noexcept
    -> LockedMint<Tag, Brand, Atoms...>;

template <typename... Atoms, ::foundation::effects::IsCtx Ctx, typename Marker, typename Tag,
          ::foundation::brand::IsFreshBrand Brand>
    requires CtxFitsLockedForeignMint<Ctx, Marker, Atoms...>
[[nodiscard]] auto mint_locked_mmap_foreign(Ctx const& ctx, Marker allocation,
                                            ::foundation::permissions::Permission<Tag, Brand>&& exclusive,
                                            ForeignDescriptor descriptor, ::foundation::core::ByteCount length,
                                            ::fixy::fs::FileOffset offset = ::fixy::fs::FileOffset{0}) noexcept
    -> LockedForeignMint<Tag, Brand, Atoms...>;

// The door of the mints to the key of a LockedMmap.  It puts the mapping
// of a map and its exclusive in the object of a Box, or gives the exclusive
// back beside the error of the map.
class LockedMmapDoor final : ::foundation::NoObject<LockedMmapDoor> {
    template <typename Locked, typename Marker, typename Tag, typename Brand>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Box<Locked>, MapRefusal<Tag, Brand>>
    lock_(Marker allocation, ::foundation::permissions::Permission<Tag, Brand>&& exclusive,
          ::foundation::core::Result<typename Locked::mapping_type, ::foundation::os::Errno> mapped) noexcept {
        for (::foundation::os::Errno const error : mapped.err())
            return ::foundation::core::err(
                MapRefusal<Tag, Brand>{LockedMapFault::map_refused, error, std::move(exclusive)});
        auto mapping = std::move(mapped).expect("a map with no error gives a mapping");
        return ::foundation::core::mint_box<Locked>(allocation, LockedMmapKey{}, std::move(exclusive),
                                                    std::move(mapping));
    }

    // The object of a map of a descriptor of a C library whose test passed, or
    // the refusal with the mapping and the exclusive (the test of a foreign
    // object).
    template <typename Locked, typename Marker, typename Tag, typename Brand>
    [[nodiscard]] static ::foundation::core::Result<
        ::foundation::core::Box<Locked>,
        ForeignMapRefusal<Tag, typename Locked::prot_type, typename Locked::share_type, Brand>>
    lock_foreign_(detail::ForeignTestKeys keys, Marker allocation,
                  ::foundation::permissions::Permission<Tag, Brand>&& exclusive,
                  ::foundation::core::Result<typename Locked::mapping_type, ::foundation::os::Errno> mapped,
                  ForeignDescriptor descriptor, ::fixy::fs::FileOffset offset) noexcept {
        using Mapping = typename Locked::mapping_type;
        using Refusal = ForeignMapRefusal<Tag, typename Locked::prot_type, typename Locked::share_type, Brand>;
        using Held = ::foundation::core::Option<Linear<Mapping>>;
        for (::foundation::os::Errno const error : mapped.err())
            return ::foundation::core::err(
                Refusal{ForeignMapFault::map_refused, error, Held{::foundation::core::none}, std::move(exclusive)});
        auto mapping = std::move(mapped).expect("a map with no error gives a mapping");
        constexpr int protection = prot_bits_of(^^typename Locked::prot_type);
        constexpr int flags = share_flags_of(^^typename Locked::share_type);
        auto const tested = detail::test_foreign_object_(keys, mapping.size(), protection, flags,
                                                         descriptor.abi_descriptor(), offset.raw());
        for (detail::ForeignTestFault const fault : tested.err())
            return ::foundation::core::err(Refusal{
                fault.fault, fault.error, Held::some(mint_linear<Mapping>(std::move(mapping))), std::move(exclusive)});
        return ::foundation::core::mint_box<Locked>(allocation, LockedMmapKey{}, std::move(exclusive),
                                                    std::move(mapping));
    }

    template <typename... FriendAtoms, ::foundation::effects::IsCtx FriendCtx, typename FriendMarker,
              typename FriendTag, ::foundation::brand::IsFreshBrand FriendBrand, class FriendKind,
              ::fixy::os::RightSet FriendRights>
        requires CtxFitsLockedFileMint<FriendCtx, FriendMarker, FriendKind, FriendRights, FriendAtoms...>
    friend auto mint_locked_mmap(FriendCtx const&, FriendMarker,
                                 ::foundation::permissions::Permission<FriendTag, FriendBrand>&&,
                                 ::fixy::os::HandleRef<FriendKind, FriendRights>, ::foundation::core::ByteCount,
                                 ::fixy::fs::FileOffset) noexcept -> LockedMint<FriendTag, FriendBrand, FriendAtoms...>;

    template <typename... FriendAtoms, ::foundation::effects::IsCtx FriendCtx, typename FriendMarker,
              typename FriendTag, ::foundation::brand::IsFreshBrand FriendBrand>
        requires CtxFitsLockedAnonMint<FriendCtx, FriendMarker, FriendAtoms...>
    friend auto mint_locked_mmap_anon(FriendCtx const&, FriendMarker,
                                      ::foundation::permissions::Permission<FriendTag, FriendBrand>&&,
                                      ::foundation::core::ByteCount) noexcept
        -> LockedMint<FriendTag, FriendBrand, FriendAtoms...>;

    template <typename... FriendAtoms, ::foundation::effects::IsCtx FriendCtx, typename FriendMarker,
              typename FriendTag, ::foundation::brand::IsFreshBrand FriendBrand>
        requires CtxFitsLockedForeignMint<FriendCtx, FriendMarker, FriendAtoms...>
    friend auto mint_locked_mmap_foreign(FriendCtx const&, FriendMarker,
                                         ::foundation::permissions::Permission<FriendTag, FriendBrand>&&,
                                         ForeignDescriptor, ::foundation::core::ByteCount,
                                         ::fixy::fs::FileOffset) noexcept
        -> LockedForeignMint<FriendTag, FriendBrand, FriendAtoms...>;
};

// The map of a file in a LockedMmap, from the byte at offset.  The pack of
// atoms, the context, the kind of the file and the rights are those of
// mint_mmap (fixy/os/Mmap.h).  The mint reads the exclusive for the map, and
// the pool of the object then holds it.  The object takes one allocation.
template <typename... Atoms, ::foundation::effects::IsCtx Ctx, typename Marker, typename Tag,
          ::foundation::brand::IsFreshBrand Brand, class Kind, ::fixy::os::RightSet Rights>
    requires CtxFitsLockedFileMint<Ctx, Marker, Kind, Rights, Atoms...>
[[nodiscard]] auto mint_locked_mmap(Ctx const& ctx, Marker allocation,
                                    ::foundation::permissions::Permission<Tag, Brand>&& exclusive,
                                    ::fixy::os::HandleRef<Kind, Rights> file, ::foundation::core::ByteCount length,
                                    ::fixy::fs::FileOffset offset) noexcept -> LockedMint<Tag, Brand, Atoms...> {
    using Locked = locked_mmap_of_t<Tag, Brand, Atoms...>;
    auto const checked =
        detail::is_huge_page_file_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fstatfs>(ctx),
                                   ::fixy::os::detail::HandleDoor::descriptor_of(file));
    for (::foundation::os::Errno const error : checked.err())
        return ::foundation::core::err(
            MapRefusal<Tag, Brand>{LockedMapFault::map_refused, error, std::move(exclusive)});
    if (checked.is_ok_and([](bool is_huge) noexcept { return is_huge; }))
        return ::foundation::core::err(MapRefusal<Tag, Brand>{LockedMapFault::huge_page_file,
                                                              ::foundation::os::Errno::einval, std::move(exclusive)});
    auto mapped = detail::mint_region_with_<typename Locked::mapping_type>(detail::region_modifiers_t<Atoms...>{}, ctx,
                                                                           exclusive, file, length, offset);
    return LockedMmapDoor::lock_<Locked>(allocation, std::move(exclusive), std::move(mapped));
}

// The map of no file in a LockedMmap, as mint_mmap_anon maps it.
template <typename... Atoms, ::foundation::effects::IsCtx Ctx, typename Marker, typename Tag,
          ::foundation::brand::IsFreshBrand Brand>
    requires CtxFitsLockedAnonMint<Ctx, Marker, Atoms...>
[[nodiscard]] auto mint_locked_mmap_anon(Ctx const& ctx, Marker allocation,
                                         ::foundation::permissions::Permission<Tag, Brand>&& exclusive,
                                         ::foundation::core::ByteCount length) noexcept
    -> LockedMint<Tag, Brand, Atoms...> {
    using Locked = locked_mmap_of_t<Tag, Brand, Atoms...>;
    auto mapped = detail::mint_region_with_<typename Locked::mapping_type>(detail::region_modifiers_t<Atoms...>{}, ctx,
                                                                           exclusive, length);
    return LockedMmapDoor::lock_<Locked>(allocation, std::move(exclusive), std::move(mapped));
}

// The map of a descriptor that a C library opened in a LockedMmap, from the
// byte at offset, such as the descriptor of shared memory.  The C library keeps
// the descriptor open for the call.  The mint tests the object (the test of a
// foreign object), and a refusal gives its cause, the mapping and the
// exclusive.  A negative descriptor gives ebadf with no call to the kernel.
template <typename... Atoms, ::foundation::effects::IsCtx Ctx, typename Marker, typename Tag,
          ::foundation::brand::IsFreshBrand Brand>
    requires CtxFitsLockedForeignMint<Ctx, Marker, Atoms...>
[[nodiscard]] auto mint_locked_mmap_foreign(Ctx const& ctx, Marker allocation,
                                            ::foundation::permissions::Permission<Tag, Brand>&& exclusive,
                                            ForeignDescriptor descriptor, ::foundation::core::ByteCount length,
                                            ::fixy::fs::FileOffset offset) noexcept
    -> LockedForeignMint<Tag, Brand, Atoms...> {
    using Locked = locked_mmap_of_t<Tag, Brand, Atoms...>;
    using Refusal = ForeignMapRefusal<Tag, typename Locked::prot_type, typename Locked::share_type, Brand>;
    using Held = ::foundation::core::Option<Linear<typename Locked::mapping_type>>;
    auto const checked = detail::is_huge_page_file_(
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fstatfs>(ctx), descriptor.abi_descriptor());
    for (::foundation::os::Errno const error : checked.err())
        return ::foundation::core::err(
            Refusal{ForeignMapFault::file_system_unread, error, Held{::foundation::core::none}, std::move(exclusive)});
    if (checked.is_ok_and([](bool is_huge) noexcept { return is_huge; }))
        return ::foundation::core::err(Refusal{ForeignMapFault::huge_page_file, ::foundation::os::Errno::einval,
                                               Held{::foundation::core::none}, std::move(exclusive)});
    auto mapped = detail::map_foreign_region_with_<typename Locked::mapping_type>(
        detail::region_modifiers_t<Atoms...>{}, ctx, exclusive, descriptor, length, offset);
    detail::ForeignTestKeys const keys{.map = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::mmap>(ctx),
                                       .advise = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::madvise>(ctx),
                                       .unmap = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::munmap>(ctx)};
    return LockedMmapDoor::lock_foreign_<Locked>(keys, allocation, std::move(exclusive), std::move(mapped), descriptor,
                                                 offset);
}

}  // namespace mmap

}  // namespace fixy
