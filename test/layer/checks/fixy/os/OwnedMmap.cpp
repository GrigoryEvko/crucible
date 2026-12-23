// The compile-time checks of fixy/os/OwnedMmap.h.

#include <fixy/os/OwnedMmap.h>

#include "../../../../foundation/owner_states.h"

#include <foundation/core/LendTable.h>
#include <foundation/core/Owner.h>

#include <cstddef>

namespace fixy {

namespace detail::owned_mmap_self_test {

static_assert(!std::is_copy_constructible_v<SmokeOwnedMmap>, "OwnedMmap must be move-only — copy would double-unmap");
static_assert(!std::is_copy_assignable_v<SmokeOwnedMmap>);
static_assert(std::is_nothrow_move_constructible_v<SmokeOwnedMmap>);
static_assert(std::is_nothrow_move_assignable_v<SmokeOwnedMmap>);
static_assert(std::is_nothrow_default_constructible_v<SmokeOwnedMmap>);
static_assert(std::is_nothrow_destructible_v<SmokeOwnedMmap>);
static_assert(sizeof(SmokeOwnedMmap) == sizeof(void*) + sizeof(std::size_t),
              "OwnedMmap is exactly {addr, len} — no hidden padding");

// The construction door, checked from a scope the class does not
// befriend.  A public constructor over an address lets a caller claim a
// mapping it never made, and the destructor unmaps whatever it holds, so
// a stack address handed in here is a stack address unmapped on scope
// exit.  mint_region is the only way to a non-empty region, and it builds
// one only from what ::mmap returned.
static_assert(!std::is_constructible_v<SmokeOwnedMmap, void*, std::size_t>,
              "The constructor that claims an address must not be public.  A caller could hand it a stack or heap "
              "address and the destructor would munmap it.  Take a region from mint_region, or from "
              "fixy::mmap::mint_mmap.");
static_assert(!std::is_constructible_v<SmokeOwnedMmap, void*>,
              "There is no one-argument form either: a region without its exact length cannot be unmapped.");
static_assert(std::is_default_constructible_v<SmokeOwnedMmap>,
              "The empty region claims nothing, so it stays reachable.");

// The brand is a type and costs no byte.  Two brands of one tag are two
// types, and neither converts to the other, so a mapping of one instance
// cannot be handed where a mapping of another is asked for.
struct DummyBrand {};
struct OtherDummyBrand {};
using BrandedSmoke = OwnedMmap<DummyTag, mmap::prot::ReadOnly, mmap::share::Private, DummyBrand>;
using OtherBrandedSmoke = OwnedMmap<DummyTag, mmap::prot::ReadOnly, mmap::share::Private, OtherDummyBrand>;
static_assert(sizeof(BrandedSmoke) == sizeof(SmokeOwnedMmap), "a brand adds no byte to a mapping");
static_assert(std::is_same_v<SmokeOwnedMmap::brand_type, ::foundation::brand::DefaultBrand>);
static_assert(std::is_same_v<BrandedSmoke::brand_type, DummyBrand>);
static_assert(!std::is_constructible_v<BrandedSmoke, OtherBrandedSmoke&&>,
              "a mapping of one brand must not become a mapping of another");
static_assert(!std::is_constructible_v<BrandedSmoke, SmokeOwnedMmap&&>, "an erased mapping must not acquire a brand");

// The leak witness admits the atom and nothing else.  A tag type, a
// pointer and an unrelated empty struct each fail the concept, which is
// what keeps release() from being reachable by accident.
struct NotAnAtom final {};
using SampleLeak = atom::leak::resource<atom::detail::leak_sample_rationale>;

template <typename Witness>
concept can_release = requires(SmokeOwnedMmap m, Witness w) { std::move(m).release(w); };

static_assert(can_release<SampleLeak>);
static_assert(!can_release<NotAnAtom>);
static_assert(!can_release<DummyTag>);
static_assert(!can_release<void*>);
static_assert(!can_release<int>);

// The release gives a ReleasedMapping, whose statement names_data_bytes the
// walk of an erased object trusts: its address is no erased object.
static_assert(std::is_same_v<decltype(std::declval<SmokeOwnedMmap>().release(SampleLeak{})), ReleasedMapping>);
static_assert(::foundation::core::ReachesNoErasedObject<ReleasedMapping>);

// The bits of each tag, pinned to the words of foundation/os/MapWords.h,
// which src/foundation/os/Syscall.cpp compares with <linux/mman.h>.
namespace word = ::foundation::os;
static_assert(mmap::prot_bits_of(^^mmap::prot::ReadOnly) == word::kProtectRead);
static_assert(mmap::prot_bits_of(^^mmap::prot::WriteCopy) == (word::kProtectRead | word::kProtectWrite));
static_assert(mmap::prot_bits_of(^^mmap::prot::ReadWrite) == (word::kProtectRead | word::kProtectWrite));
static_assert(mmap::prot_bits_of(^^mmap::prot::Exec) == (word::kProtectRead | word::kProtectExecute));
static_assert((mmap::prot_bits_of(^^mmap::prot::Exec) & word::kProtectWrite) == 0,
              "W^X: prot::Exec must NOT include PROT_WRITE");
static_assert(mmap::share_flags_of(^^mmap::share::Private) == word::kMapPrivate);
static_assert(mmap::share_flags_of(^^mmap::share::Shared) == word::kMapShared);
static_assert(mmap::share_flags_of(^^mmap::share::Anonymous) == (word::kMapPrivate | word::kMapAnonymous),
              "an anonymous region is private: the kernel keeps a NUMA binding only for a private range");

// The gate, one clause at a time.
using IoBlockCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Test,
    ::foundation::effects::Row<::foundation::effects::Effect::Test, ::foundation::effects::Effect::IO,
                               ::foundation::effects::Effect::Block>>;
using IoOnlyCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Test,
    ::foundation::effects::Row<::foundation::effects::Effect::Test, ::foundation::effects::Effect::IO>>;
using Jit = ::fixy::atom::mmap::trusted_jit;

static_assert(mmap::CtxFitsRegionMint<IoBlockCtx, mmap::prot::ReadOnly, mmap::share::Private>);
static_assert(mmap::CtxFitsRegionMint<IoBlockCtx, mmap::prot::WriteCopy, mmap::share::Anonymous, mmap::share::Locked,
                                      mmap::share::Populate>);
static_assert(!mmap::CtxFitsRegionMint<IoOnlyCtx, mmap::prot::ReadOnly, mmap::share::Private>,
              "a context without Block must not map: the call can park on page-cache pressure.");
static_assert(!mmap::CtxFitsRegionMint<::foundation::effects::Ctx<>, mmap::prot::ReadOnly, mmap::share::Private>);
static_assert(!mmap::CtxFitsRegionMint<IoBlockCtx, mmap::prot::Exec, mmap::share::Private>,
              "an executable page needs the trusted_jit atom.");
static_assert(mmap::CtxFitsRegionMint<IoBlockCtx, mmap::prot::Exec, mmap::share::Private, Jit>);
static_assert(!mmap::CtxFitsRegionMint<IoBlockCtx, mmap::prot::ReadOnly, mmap::share::Anonymous, mmap::share::Shared>,
              "a primary share mode is part of the type and is not a modifier: a shared range must not pass for an "
              "anonymous private one.");
static_assert(!mmap::CtxFitsRegionMint<IoBlockCtx, mmap::prot::ReadOnly, mmap::share::Private, mmap::share::Locked,
                                       mmap::share::Locked>,
              "a repeated modifier names nothing new.");
static_assert(!mmap::CtxFitsRegionMint<IoBlockCtx, int, mmap::share::Private>, "a prot tag with no bits is refused.");

// The source of a map: the rights of the handle of a file, one form for
// each source.
using os::RightSet;
static_assert(mmap::file_map_rights<mmap::prot::ReadOnly, mmap::share::Shared>() == RightSet::map);
static_assert(mmap::file_map_rights<mmap::prot::ReadWrite, mmap::share::Private>() == RightSet::map,
              "the stores of a private map reach no file");
static_assert(mmap::file_map_rights<mmap::prot::ReadWrite, mmap::share::Shared>()
                  == (RightSet::map | RightSet::read | RightSet::write),
              "the stores of a shared map reach the file");
using FileKind = os::kind::File;
using SealedKind = os::kind::SealedMemory;
using Faults = ::fixy::atom::mmap::faults_on_truncate;
template <class Prot, class Share, class Kind, RightSet Held, class... Modifiers>
inline constexpr bool maps_file = mmap::CtxFitsFileRegionMint<IoBlockCtx, Prot, Share, Kind, Held, Modifiers...>;

static_assert(maps_file<mmap::prot::ReadOnly, mmap::share::Shared, FileKind, RightSet::map, Faults>);
static_assert(!maps_file<mmap::prot::ReadOnly, mmap::share::Shared, FileKind, RightSet::write, Faults>,
              "a handle with no map right maps nothing.");
static_assert(!maps_file<mmap::prot::ReadWrite, mmap::share::Shared, FileKind, RightSet::map, Faults>,
              "a shared map that writes needs the read and the write right.");
static_assert(!maps_file<mmap::prot::WriteCopy, mmap::share::Anonymous, FileKind, RightSet::map>,
              "an anonymous map takes no file.");

// The end of a shared file: a shared map of a regular file needs its licence,
// and sealed memory needs none and has only shared maps.
static_assert(!maps_file<mmap::prot::ReadOnly, mmap::share::Shared, FileKind, RightSet::map>,
              "a shared map of a regular file needs the licence faults_on_truncate.");
static_assert(!maps_file<mmap::prot::ReadOnly, mmap::share::Shared, FileKind, RightSet::map, Jit>,
              "a licence of an executable page is no licence of a shared file.");
static_assert(maps_file<mmap::prot::ReadOnly, mmap::share::Shared, SealedKind, RightSet::map>);
static_assert(maps_file<mmap::prot::ReadWrite, mmap::share::Shared, SealedKind,
                        RightSet::map | RightSet::read | RightSet::write>);
static_assert(!maps_file<mmap::prot::ReadOnly, mmap::share::Private, SealedKind, RightSet::map>,
              "sealed memory has only shared maps.");
static_assert(!maps_file<mmap::prot::ReadOnly, mmap::share::Shared, os::kind::Directory, RightSet::map, Faults>,
              "a map of a file takes a regular file or sealed memory.");

// The private map of a file: it needs its own licence, and no licence of
// another map is one.
using Unchanged = ::fixy::atom::mmap::unchanged_file;
static_assert(maps_file<mmap::prot::ReadOnly, mmap::share::Private, FileKind, RightSet::map, Unchanged>);
static_assert(maps_file<mmap::prot::WriteCopy, mmap::share::Private, FileKind, RightSet::map, Unchanged>);
static_assert(!maps_file<mmap::prot::ReadOnly, mmap::share::Private, FileKind, RightSet::map>,
              "a private map of a regular file needs the licence unchanged_file.");
static_assert(!maps_file<mmap::prot::ReadOnly, mmap::share::Private, FileKind, RightSet::map, Faults>,
              "the licence of a shared map says nothing of the bytes of the file.");
static_assert(!maps_file<mmap::prot::ReadOnly, mmap::share::Shared, FileKind, RightSet::map, Unchanged>,
              "the licence of a private map is none of a shared one.");
static_assert(!maps_file<mmap::prot::Exec, mmap::share::Private, FileKind, RightSet::map, Jit>,
              "the licence of an executable page is none of the private map of its file.");
static_assert(maps_file<mmap::prot::Exec, mmap::share::Private, FileKind, RightSet::map, Jit, Unchanged>);

// The copy of a file: read-only memory with no file, and the positioned reads.
inline constexpr RightSet kReadAt = RightSet::read | RightSet::seek;
static_assert(mmap::CtxFitsFileCopyMint<IoBlockCtx, mmap::prot::ReadOnly, mmap::share::Anonymous, kReadAt>);
static_assert(!mmap::CtxFitsFileCopyMint<IoBlockCtx, mmap::prot::ReadOnly, mmap::share::Anonymous, RightSet::read>,
              "a positioned read needs the seek right.");
static_assert(!mmap::CtxFitsFileCopyMint<IoBlockCtx, mmap::prot::ReadOnly, mmap::share::Anonymous, RightSet::map>,
              "a copy maps no file, so the map right gives none.");
static_assert(!mmap::CtxFitsFileCopyMint<IoBlockCtx, mmap::prot::WriteCopy, mmap::share::Anonymous, kReadAt>,
              "a copy is read-only.");
static_assert(!mmap::CtxFitsFileCopyMint<IoBlockCtx, mmap::prot::ReadOnly, mmap::share::Private, kReadAt>);
static_assert(!mmap::CtxFitsFileCopyMint<IoOnlyCtx, mmap::prot::ReadOnly, mmap::share::Anonymous, kReadAt>,
              "a copy reads the file, so its context admits a call that can wait.");
static_assert(mmap::CtxFitsAnonRegionMint<IoBlockCtx, mmap::prot::WriteCopy, mmap::share::Anonymous>);
static_assert(!mmap::CtxFitsAnonRegionMint<IoBlockCtx, mmap::prot::ReadOnly, mmap::share::Private>);
static_assert(mmap::CtxFitsForeignRegionMap<IoBlockCtx, mmap::prot::ReadOnly, mmap::share::Shared>);
static_assert(!mmap::CtxFitsForeignRegionMap<IoBlockCtx, mmap::prot::WriteCopy, mmap::share::Anonymous>);

// A tag with no row is refused, and so is a tag with a cv-qualifier,
// which is another type.  An alias of a tag is the tag.
struct NotAProt final {};
using ReadOnlyAlias = mmap::prot::ReadOnly;
static_assert(!mmap::MappedProt<NotAProt> && !mmap::MappedProt<const mmap::prot::ReadOnly>);
static_assert(mmap::MappedProt<ReadOnlyAlias>);
static_assert(mmap::PrimaryShare<mmap::share::Anonymous> && !mmap::PrimaryShare<mmap::share::Locked>);

// The share Frozen is a shared map that only reads a frozen kind, and its view
// is a plain View.  A frozen kind takes no other share, and no other kind and
// no foreign descriptor takes the share Frozen.
static_assert(mmap::PrimaryShare<mmap::share::Frozen>
              && mmap::share_flags_of(^^mmap::share::Frozen) == ::foundation::os::kMapShared);
static_assert(std::is_same_v<mmap::mapping_view_t<mmap::share::Frozen, std::byte const>,
                             ::foundation::core::View<std::byte const>>);
static_assert(mmap::FrozenFileKind<::fixy::os::kind::VerityFile>
              && mmap::FrozenFileKind<::fixy::os::kind::ImmutableMemory>
              && !mmap::FrozenFileKind<::fixy::os::kind::SealedMemory>
              && !mmap::FrozenFileKind<::fixy::os::kind::File>);
static_assert(mmap::FrozenMapIsProven<::fixy::os::kind::VerityFile, mmap::prot::ReadOnly, mmap::share::Frozen>);
static_assert(!mmap::FrozenMapIsProven<::fixy::os::kind::ImmutableMemory, mmap::prot::ReadWrite, mmap::share::Frozen>,
              "a frozen map only reads");
static_assert(!mmap::FrozenMapIsProven<::fixy::os::kind::ImmutableMemory, mmap::prot::ReadOnly, mmap::share::Shared>
                  && !mmap::FrozenMapIsProven<::fixy::os::kind::VerityFile, mmap::prot::ReadOnly, mmap::share::Private>,
              "a frozen kind takes only the share Frozen");
static_assert(
    !mmap::FrozenMapIsProven<::fixy::os::kind::File, mmap::prot::ReadOnly, mmap::share::Frozen>
        && !mmap::FrozenMapIsProven<::fixy::os::kind::SealedMemory, mmap::prot::ReadOnly, mmap::share::Frozen>,
    "the share Frozen takes only a frozen kind");
static_assert(!mmap::CtxFitsForeignRegionMap<IoBlockCtx, mmap::prot::ReadOnly, mmap::share::Frozen>,
              "a foreign descriptor has no proof of a frozen kind");
static_assert(mmap::RegionModifier<mmap::share::Locked> && !mmap::RegionModifier<mmap::share::Private>);
static_assert(mmap::RegionModifier<Jit> && mmap::RegionModifier<Faults> && mmap::RegionModifier<Unchanged>
              && !mmap::RegionLicence<mmap::share::Locked>);
static_assert(mmap::detail::modifier_flags<Faults>() == 0 && mmap::detail::modifier_flags<Jit>() == 0
                  && mmap::detail::modifier_flags<Unchanged>() == 0,
              "a licence adds no bit to the map");

// The W^X rule reads the bits of each row: no row writes and executes,
// and each row that executes asks for the licence.
static_assert(mmap::ExecIsLicensed<mmap::prot::ReadWrite> && !mmap::ExecIsLicensed<mmap::prot::Exec>);
static_assert(mmap::ExecIsLicensed<mmap::prot::Exec, Jit> && !mmap::ExecIsLicensed<NotAProt, Jit>);

// The ring ticket.  The extent of a ring is a power of two.  The commit words
// of a ticket differ from zero and from the words of each other ticket, and
// they increase with the ticket, also for the largest one.
static_assert(mmap::RingExtent<1> && mmap::RingExtent<4096>);
static_assert(!mmap::RingExtent<0> && !mmap::RingExtent<3> && !mmap::RingExtent<::foundation::core::dynamic_extent>);

consteval bool commit_words_increase() {
    std::uint64_t last = 0;
    for (std::uint64_t claim = 0; claim < 64; ++claim) {
        mmap::RingTicket const ticket = mmap::RingTicket::mask(claim);
        std::uint64_t const busy = mmap::detail::busy_commit_(ticket);
        std::uint64_t const whole = mmap::detail::whole_commit_(ticket);
        if (busy <= last || whole <= busy) return false;
        last = whole;
    }
    mmap::RingTicket const largest = mmap::RingTicket::mask(std::uint64_t{0} - 1);
    return mmap::detail::whole_commit_(largest) > mmap::detail::busy_commit_(largest)
        && mmap::detail::busy_commit_(largest) > last;
}
static_assert(commit_words_increase());

// A count below zero and a count that no ticket has give no ticket.
static_assert(mmap::RingTicket::check(std::uint64_t{0} - 1).is_none());
static_assert(mmap::RingTicket::check(std::uint64_t{1} << 62U).is_none());
static_assert(mmap::RingTicket::check((std::uint64_t{1} << 62U) - 1).is_some());

}  // namespace detail::owned_mmap_self_test

// The row of OwnedMmap in the lend table of the base (the words of
// foundation/core/LendTable.h, and the table in its check file).
//   gives out                      data, view<T>, view_at<T>
//   doors that end, move or free   none (release takes an rvalue)
//   mark                           none
//   step                           flow_kind
//   rule                           agrees
namespace detail::owned_mmap_lend_row {

namespace core = ::foundation::core;
using Mapped = owned_mmap_self_test::BrandedSmoke;

template <class Owner>
concept GivesMappingOut = requires(Owner const& owner) {
    owner.data();
    owner.template view<std::byte const>();
};

static_assert(!core::GivesBorrowOut<Mapped> && GivesMappingOut<Mapped>);
static_assert(core::holds_row<Mapped>(core::LendClass::gives_out, core::StorageMark::bare, core::LendStep::flow_kind,
                                      core::LendRule::agrees));
static_assert(!core::holds_row<Mapped>(core::LendClass::gives_out, core::StorageMark::owns_its_storage,
                                       core::LendStep::storage_stays, core::LendRule::agrees));

}  // namespace detail::owned_mmap_lend_row

// Each owner state of fixy names facts of its storage: a mapping, a thread and the run
// of a region hold no storage of the heap (test/foundation/owner_states.h).  The walk
// units of test/layer read this statement after each header of the tree.
inline constexpr std::meta::access_context kStateWalk = std::meta::access_context::current();
static_assert(::crucible::test::proves_each_state(std::meta::members_of(owner_state_home, kStateWalk)));
static_assert(::crucible::test::count_unsampled_states(std::meta::members_of(owner_state_home, kStateWalk)) == 0,
              "an owner state takes template arguments of a shape that no sample of owner_states.h has");
static_assert(::crucible::test::count_silent_states(std::meta::members_of(owner_state_home, kStateWalk)) == 0,
              "an owner state names the facts of its storage, or it says NoHeapStorage");

}  // namespace fixy
