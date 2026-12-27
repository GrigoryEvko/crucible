// The bodies of the window door of the allocator of the base
// (foundation/alloc/Window.h).  Each call of the kernel goes through the page
// source of foundation/os/PageSource.h, so this file includes no system
// header.

#include <foundation/alloc/Window.h>

#include <foundation/Platform.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/FreePages.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/RecordLease.h>
#include <foundation/alloc/RecordTable.h>
#include <foundation/alloc/Records.h>
#include <foundation/alloc/TakeRefusal.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Format.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Side.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/NumaNode.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>
#include <foundation/os/WakeWord.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::alloc {

namespace detail {

struct WindowRecordDoor {
    // The biased map of a window whose map starts MAP_OFFSET bytes after the
    // first byte of the region.  The sum wraps for a window above the map,
    // and the read of an entry of the window wraps back (the map read).
    [[nodiscard]] static BiasedChunkMap map_of(RegionBase region, core::ByteCount map_offset,
                                               WindowBase window) noexcept {
        std::uint64_t const map = static_cast<std::uint64_t>(region.value()) + map_offset.raw();
        std::uint64_t const window_chunks = static_cast<std::uint64_t>(window.value()) >> kChunkShift;
        return BiasedChunkMap{map - (window_chunks << 1)};
    }

    [[nodiscard]] static WindowRecord record_of(WindowBase base, WindowLength length, BiasedChunkMap chunk_map,
                                                RegionBase region_base, RegionLength region_length) noexcept {
        return WindowRecord{base, length, chunk_map, region_base, region_length};
    }

    [[nodiscard]] static Window window_of(os::Reservation&& window, os::Reservation&& region, MetadataLayout layout,
                                          WindowRecord record) noexcept {
        return Window{std::move(window), std::move(region), layout, record};
    }

    static void place(WindowTable& table, WindowSlot slot, WindowRecord record) noexcept {
        table.records_[slot.raw()] = record;
    }

    // The text of the diagnostic, which a call empties first and a refusal
    // writes (the full window).
    [[nodiscard]] static core::FixedText<kWindowDiagnosticBytes>& text_of(WindowDiagnostic& diagnostic) noexcept {
        return diagnostic.text_;
    }

    static void set_refusal(WindowDiagnostic& diagnostic, os::Errno refusal) noexcept { diagnostic.refusal_ = refusal; }
};

}  // namespace detail

namespace {

// Ladder: rung R reserves 1 TiB >> (2 * R), from 1 TiB to 1 GiB.  A build
// with ThreadSanitizer starts at 64 GiB.
constexpr std::size_t kRungCount = 6;
#if defined(__SANITIZE_THREAD__)
constexpr std::size_t kFirstRung = 2;
#else
constexpr std::size_t kFirstRung = 0;
#endif

// A rung of the ladder.
using Rung = core::Index<kRungCount>;

[[nodiscard]] constexpr core::ByteCount rung_bytes(Rung rung) noexcept {
    return core::ByteCount{(std::size_t{1} << 40) >> (2 * rung.raw())};
}

[[nodiscard]] os::RangeStart start_at(core::ByteCount offset) noexcept {
    return core::side_as<os::side::RangeStart>(offset);
}

// Commits the part of RESERVATION of BYTES bytes at START.  Each part that
// this file asks for is inside the reservation and a whole count of pages.
[[nodiscard]] core::Result<core::Unit, os::Errno> commit_part(os::Reservation& reservation, os::RangeStart start,
                                                              core::ByteCount bytes) noexcept {
    os::ReservedRange const range =
        reservation.range(start, bytes).expect("the window door asks for a whole part inside its reservation");
    CRUCIBLE_TRY(committed, reservation.commit(range));
    static_cast<void>(committed);
    return core::Unit{};
}

// The window and the region of one rung, or the refusal of the kernel.
[[nodiscard]] core::Result<Window, os::Errno> reserve_rung(core::ByteCount window_bytes, os::ReserveCap cap) noexcept {
    MetadataLayout const layout = MetadataLayout::of(core::ElementCount{window_bytes.raw() >> kChunkShift});
    // The kernel counts no byte of the two reserves.  The window commits in
    // small steps, and each step passes the count, so the count would refuse no
    // take.  At a fork the kernel compares the whole committed area with the
    // host, and an area with a count could then refuse the fork.  A span is one
    // request of its caller, so its reserve counts (os::reserve_counted in
    // src/foundation/alloc/Spans.cpp).
    CRUCIBLE_TRY(window, os::reserve(window_bytes, os::ReserveAlignment::huge_page, cap));
    CRUCIBLE_TRY(region, os::reserve(layout.region_bytes(), os::ReserveAlignment::huge_page, cap));
    // The chunk map commits whole, so each read of an entry reads a page.
    CRUCIBLE_TRY(map_committed, commit_part(region, start_at(layout.map_offset()), layout.map_bytes()));
    static_cast<void>(map_committed);
    WindowBase const window_base = core::side_as<side::WindowBase>(AddressWord{window.address_of(window.whole())});
    RegionBase const region_base = core::side_as<side::RegionBase>(AddressWord{region.address_of(region.whole())});
    WindowRecord const record = detail::WindowRecordDoor::record_of(
        window_base, core::side_as<side::WindowLength>(window_bytes),
        detail::WindowRecordDoor::map_of(region_base, layout.map_offset(), window_base), region_base,
        core::side_as<side::RegionLength>(layout.region_bytes()));
    return detail::WindowRecordDoor::window_of(std::move(window), std::move(region), layout, record);
}

// The place of the chunk records and of the slab records of a window in its
// region (the region of foundation/alloc/Metadata.h).  A window that moved
// has the empty record and no region, so its two tables hold no record.
[[nodiscard]] RecordPlace chunk_records_place(WindowRecord const& record, MetadataLayout const& layout) noexcept {
    core::ByteCount const step{kMetadataStepBytes};
    if (record.is_empty())
        return RecordPlace{core::ByteCount{std::size_t{0}}, core::ElementCount{std::size_t{0}}, step};
    return RecordPlace{layout.chunk_records_offset(), core::ElementCount{record.chunk_count()}, step};
}

[[nodiscard]] RecordPlace slab_records_place(WindowRecord const& record, MetadataLayout const& layout) noexcept {
    core::ByteCount const step{kMetadataStepBytes};
    if (record.is_empty())
        return RecordPlace{core::ByteCount{std::size_t{0}}, core::ElementCount{std::size_t{0}}, step};
    return RecordPlace{layout.slab_records_offset(), core::ElementCount{record.chunk_count() * kUnitsPerChunk}, step};
}

// Writes the remedy of a refusal of each rung into the diagnostic (the full
// window).  A text past the capacity keeps its first characters.
CRUCIBLE_COLD void write_full_window(WindowDiagnostic& diagnostic, os::Errno refusal) noexcept {
    Rung const first{core::index<kFirstRung>()};
    detail::WindowRecordDoor::set_refusal(diagnostic, refusal);
    static_cast<void>(core::format(detail::WindowRecordDoor::text_of(diagnostic),
                                   "foundation: the window door got no window of the allocator. The page source "
                                   "refused each size of the ladder from {} GiB to 1 GiB of address space, the last "
                                   "with {}. Raise the address-space limit of the process (ulimit -v) or "
                                   "vm.max_map_count, or end other mappings of the process, and start it again.",
                                   rung_bytes(first).raw() >> 30, core::enum_name_text(refusal)));
}

}  // namespace

namespace detail {

core::Result<Window, WindowFull> reserve_window_(os::ReserveCap cap, WindowDiagnostic& diagnostic) noexcept {
    WindowRecordDoor::text_of(diagnostic) = core::FixedText<kWindowDiagnosticBytes>{};
    os::Errno refusal = os::Errno::enomem;
    for (std::size_t raw = kFirstRung; raw < kRungCount; ++raw) {
        Rung const rung = Rung::check(raw).expect("each rung of the loop is below kRungCount");
        core::Result<Window, os::Errno> taken = reserve_rung(rung_bytes(rung), cap);
        if (taken.is_ok()) {
            return std::move(taken).map_err([](os::Errno) noexcept { return WindowFull::no_address_space; });
        }
        refusal = taken.err().value_or(os::Errno::enomem);
    }
    write_full_window(diagnostic, refusal);
    return core::err(WindowFull::no_address_space);
}

}  // namespace detail

Window::Window(os::Reservation&& window, os::Reservation&& region, MetadataLayout layout, WindowRecord record) noexcept
    : window_{std::move(window)}, region_{std::move(region)}, layout_{layout}, record_{record} {}

void Window::write_owner_(ChunkIndex chunk, ChunkOwner owner) noexcept {
    CRUCIBLE_FATAL_INVARIANT(chunk.raw() < record_.chunk_count());
    std::uint64_t const map = static_cast<std::uint64_t>(record_.region_base()) + layout_.map_offset().raw();
    std::uint64_t const entry = map + std::uint64_t{chunk.raw()} * sizeof(ChunkOwner);
    // The entry is an Atomic<ChunkOwner> cell, so a census of another heap
    // can read it at the same time (the map read of OwnerMap.h).
    __builtin_bit_cast(core::Atomic<ChunkOwner>*, entry)->store_release(owner);
}

ChunkSource::ChunkSource(Window&& window) noexcept
    : window_{std::move(window)},
      chunk_records_{window_.region_, chunk_records_place(window_.record_, window_.layout_)},
      slab_records_{window_.region_, slab_records_place(window_.record_, window_.layout_)} {}

core::Result<ClaimedChunk, TakeRefusal> ChunkSource::claim_chunk() noexcept {
    std::uint64_t const count = window_.record_.chunk_count();
    std::uint32_t seen = next_chunk_.load_acquire();
    for (;;) {
        std::uint32_t chunk = seen;
        if (is_guard_chunk(ChunkIndex{chunk})) ++chunk;
        if (chunk >= count) return core::err(TakeRefusal{TakePart::window_full, os::Errno::enomem});
        CRUCIBLE_TRY(_, commit_chunk_(ChunkIndex{chunk}));
        core::Result<core::Unit, core::CasRefusal<std::uint32_t>> const moved =
            next_chunk_.cas_acq_rel(seen, chunk + 1);
        if (moved.is_ok()) return mint_claimed_(ChunkIndex{chunk});
        seen = moved.err().expect("a refused compare-and-swap holds the word that it read").observed;
    }
}

core::Result<core::Unit, TakeRefusal> ChunkSource::commit_chunk_(ChunkIndex chunk) noexcept {
    auto const refused_memory = [](os::Errno error) noexcept { return TakeRefusal{TakePart::chunk_memory, error}; };
    auto const refused_records = [](os::Errno error) noexcept { return TakeRefusal{TakePart::chunk_records, error}; };
    CRUCIBLE_TRY(extent, commit_extent_of(chunk).map_err(refused_memory));
    static_cast<void>(extent);
    CRUCIBLE_TRY(record, chunk_records_.commit_through(RecordIndex{chunk.raw()}).map_err(refused_records));
    static_cast<void>(record);
    // The records of the units of the chunk lie side by side, so the commit
    // up to the last one commits each of them.
    RecordIndex const last_unit{chunk.raw() * kUnitsPerChunk + (kUnitsPerChunk - 1)};
    return slab_records_.commit_through(last_unit).map_err(refused_records);
}

namespace {

// The extent of a chunk of a window.  A window holds at most kMostExtents
// extents, so a chunk of the window has one.
[[nodiscard]] ExtentIndex extent_of(ChunkIndex chunk) noexcept {
    return ExtentIndex::check(chunk.raw() >> (kExtentShift - kChunkShift))
        .expect("a window holds at most 1 TiB of extents");
}

// Arms the fork epoch of foundation/os/Fork.h before the first claim that a
// child must take over, so each later fork raises the epoch of its child
// (the claim of an extent and the fork rule of the dirty chunks).  A refused
// arm ends the process with the error.  Complexity: one load after the first
// arm.
void arm_fork_epoch_of_source() noexcept {
    os::arm_fork_epoch().match([](core::Unit) noexcept {},
                               [](os::Errno error) noexcept {
                                   core::fatal("foundation: the C library refused the fork handlers of a chunk source "
                                               "of the allocator, with {}, so a fork in the middle of a claim could "
                                               "leave a child that waits for the claim for ever",
                                               core::enum_name_text(error));
                               });
}

// The claim mark of this process (the claim of an extent): the fork epoch,
// folded to 31 bits, plus one, which is neither free nor committed.
[[nodiscard]] std::uint32_t extent_claim_mark() noexcept {
    return core::wrapping_narrow<std::uint32_t>(os::current_fork_epoch().raw() & 0x7FFFFFFFU) + 1U;
}

// The first byte of a chunk of the window, for the poison doors of the
// sanitizer (the dirty chunks).  The chunk lies in the window, which stays
// mapped for the life of its source.
[[nodiscard]] void const* first_byte_of_chunk(WindowRecord const& record, ChunkIndex chunk) noexcept {
    return __builtin_bit_cast(void const*, static_cast<std::uint64_t>(record.address_of(chunk)));
}

}  // namespace

bool ChunkSource::is_extent_committed(ChunkIndex chunk) const noexcept {
    CRUCIBLE_FATAL_INVARIANT(chunk.raw() < window_.record_.chunk_count());
    return extent_states_.at(extent_of(chunk)).load_acquire() == kExtentCommitted;
}

core::Result<core::Unit, os::Errno> ChunkSource::commit_extent_of(ChunkIndex chunk) noexcept {
    CRUCIBLE_FATAL_INVARIANT(chunk.raw() < window_.record_.chunk_count());
    CRUCIBLE_FATAL_INVARIANT(!is_guard_chunk(chunk));
    if (is_extent_committed(chunk)) return core::Unit{};
    arm_fork_epoch_of_source();
    ExtentIndex const extent = extent_of(chunk);
    std::uint32_t const mark = extent_claim_mark();
    for (;;) {
        std::uint32_t const seen = extent_states_.at(extent).load_acquire();
        if (seen == kExtentCommitted) return core::Unit{};
        if (seen == mark) {
            wait_for_extent_(extent, mark);
            continue;
        }
        // A free word, or the mark of a parent that a fork stopped, which no
        // thread of this process ends: the claim takes the word.  The element
        // door writes no state of the array itself.
        bool is_claimed = false;
        extent_states_.with_element(extent, [seen, mark, &is_claimed](core::Atomic<std::uint32_t>& word) noexcept {
            is_claimed = word.cas_acq_rel(seen, mark).is_ok();
        });
        if (is_claimed) return commit_claimed_extent_(extent);
    }
}

core::Result<core::Unit, os::Errno> ChunkSource::commit_claimed_extent_(ExtentIndex extent) noexcept {
    os::ReservedRange const range =
        window_.window_
            .range(start_at(core::ByteCount{extent.raw() << kExtentShift}), core::ByteCount{kExtentBytes - kChunkBytes})
            .expect("an extent less its guard chunk lies inside the window");
    core::Result<os::CommittedRange, os::Errno> committed = window_.window_.commit(range);
    if (committed.is_err()) {
        // The claim goes back, so each loser wakes and one of them claims the
        // extent again, and a later commit tries again.
        end_extent_claim_(extent, kExtentFree);
        return core::err(committed.err().value_or(os::Errno::enomem));
    }
    os::CommittedRange const whole = std::move(committed).expect("the test above found the committed range");
    core::Immortal<os::CommittedRange>& slot = extent_ranges_[extent.raw()];
    if (!slot.is_filled()) {
        static_cast<void>(slot.fill(whole));
    } else {
        // A fork came between the fill and the store of committed of a thread of the parent, and
        // this child took the claim over.  Each commit of an extent gives the same range.
        os::CommittedRange const& held = *slot.get();
        os::RangeStart const held_start = held.start();
        os::RangeStart const start = whole.start();
        CRUCIBLE_FATAL_INVARIANT(held_start.value() == start.value() && held.size() == whole.size());
    }
    end_extent_claim_(extent, kExtentCommitted);
    return core::Unit{};
}

void ChunkSource::wait_for_extent_(ExtentIndex extent, std::uint32_t mark) const noexcept {
    core::Atomic<std::uint32_t> const& word = extent_states_.at(extent);
    // The wait holds once the word leaves the mark: the winner stored
    // committed, or gave the claim back.
    auto has_left_mark = [&word, mark]() noexcept { return word.load_acquire() != mark; };
    // One futex wait on the word while it holds the mark.  A wake can be
    // spurious, and the engine reads the predicate after each park.
    auto park_on_word = [&word, mark]() noexcept {
        os::wait_word_while(word, mark);
        return os::ParkOutcome::woke;
    };
    // The base holds no measured budget of the process yet, so the loser
    // knows no fact and parks at once (WaitBudget::zero() of
    // foundation/os/WaitBudget.h).  The park never gives up.
    os::WaitOutcome const outcome = os::WaitEngine::spin_then_park(os::WaitBudget::zero(), has_left_mark, park_on_word);
    CRUCIBLE_FATAL_INVARIANT(outcome == os::WaitOutcome::held);
}

void ChunkSource::end_extent_claim_(ExtentIndex extent, std::uint32_t state) noexcept {
    extent_states_.with_element(extent,
                                [state](core::Atomic<std::uint32_t>& word) noexcept { word.store_release(state); });
    os::wake_word_waiters(extent_states_.at(extent));
}

void ChunkSource::mark_extent_claimed_(ChunkIndex chunk) noexcept {
    arm_fork_epoch_of_source();
    std::uint32_t const mark = extent_claim_mark();
    extent_states_.with_element(extent_of(chunk),
                                [mark](core::Atomic<std::uint32_t>& word) noexcept { word.store_release(mark); });
}

void ChunkSource::free_extent_claim_(ChunkIndex chunk) noexcept { end_extent_claim_(extent_of(chunk), kExtentFree); }

core::Option<os::CommittedRange> ChunkSource::committed_extent_of_(ChunkIndex chunk) const noexcept {
    if (!is_extent_committed(chunk)) return core::none;
    return core::Option<os::CommittedRange>::some(*extent_ranges_[extent_of(chunk).raw()].get());
}

OwnedChunk ChunkSource::start_chunk(ClaimedChunk claimed, ChunkOwner owner) noexcept {
    // The claim is linear and this door ends it, so each chunk has one start,
    // and its record is built one time (the voucher of
    // foundation/alloc/Metadata.h).
    ChunkIndex const chunk = claimed.chunk();
    ::foundation::linear::drop(std::move(claimed));
    CRUCIBLE_FATAL_INVARIANT(owner != ChunkOwner::none && owner != ChunkOwner::span);
    ChunkBuilt const chunk_built = chunk_records_.build(RecordIndex{chunk.raw()});
    ChunkView const view = chunk_records_.view();
    view.at(chunk_built)->set_owner(owner);
    // No page of a fresh chunk has a frame (the page sets of
    // foundation/alloc/Metadata.h).
    view.at(chunk_built)->set_unit_set(PageSet::clean, kEachUnit);
    // The first life of the chunk starts, and the owner heap keeps the chunk
    // by its address, so the owned lease parks in the record (the chunk
    // states of foundation/alloc/Metadata.h).
    mint_record_lease<ChunkOwned>(detail::RecordLeaseKey{}, view, chunk_built).park(detail::RecordLeaseKey{});
    window_.write_owner_(chunk, owner);
    process_held_memory.note_mapped(core::ByteCount{kChunkBytes});
    return mint_owned_(chunk);
}

void ChunkSource::set_owner(OwnedChunk chunk, ChunkOwner owner) noexcept {
    CRUCIBLE_FATAL_INVARIANT(owner != ChunkOwner::none && owner != ChunkOwner::span);
    ChunkView const view = chunk_records_.view();
    ChunkBuilt const built = ChunkVoucher::chunk_of(chunk);
    // One life of a chunk is one owner: the OwnedChunk of the giver ends its
    // life, the generation steps, and a life of the taker starts.
    resume_record_lease<ChunkOwned>(detail::RecordLeaseKey{}, view, built).end(chunk);
    view.at(built)->set_owner(owner);
    mint_record_lease<ChunkOwned>(detail::RecordLeaseKey{}, view, built).park(detail::RecordLeaseKey{});
    window_.write_owner_(chunk.chunk(), owner);
}

SlabBuilt ChunkSource::start_slab(OwnedChunk chunk, UnitIndex unit) noexcept {
    auto const meta = chunk_records_.view().at(ChunkVoucher::chunk_of(chunk));
    // A second start of one unit ends the process here, so the record of a
    // unit is built one time in each life of its chunk (the voucher of
    // foundation/alloc/Metadata.h).
    CRUCIBLE_FATAL_INVARIANT(((static_cast<std::uint32_t>(meta->built_units()) >> unit.raw()) & 1U) == 0);
    std::uint32_t const index = chunk.chunk().raw() * kUnitsPerChunk + core::wrapping_narrow<std::uint32_t>(unit.raw());
    SlabBuilt const built = slab_records_.build(RecordIndex{index});
    mark_built_(*meta, unit);
    return built;
}

bool ChunkSource::holds_no_live_slot_(ChunkMeta const& meta, ChunkBuilt chunk) const noexcept {
    if (meta.role() == ChunkRole::large_runs) return meta.free_units() == kAllUnitsFree;
    ChunkView const chunks = chunk_records_.view();
    SlabView const slabs = slab_records_.view();
    for (UnitIndex const unit : core::IndexRange<kUnitsPerChunk>{}) {
        core::Option<SlabBuilt> slab = ChunkVoucher::slab_of(chunks, chunk, unit);
        if (slab.is_none()) continue;
        auto const record = slabs.at(std::move(slab).expect("the test above found a built unit"));
        // A unit whose record names no class has no bitmap, and it holds no
        // block.  The slots of a class come from the table of the slot facts,
        // as the refill reads them.
        core::Option<SizeClass> const size_class = record->size_class();
        if (size_class.is_none()) continue;
        std::uint32_t const slots = detail::slot_facts_of(size_class).slab_slots;
        if (std::uint32_t{record->free_count().raw()} != slots) return false;
    }
    return true;
}

core::Result<core::Unit, ChunkRelease> ChunkSource::release_chunk(OwnedChunk chunk, os::NumaNodeId node) noexcept {
    std::uint32_t const epoch = dirty_epoch_.load_acquire();
    CRUCIBLE_TRY(built, end_owned_life_(std::move(chunk), epoch));
    dirty_generation_(epoch).push(chunk_records_.view(), node, built);
    return core::Unit{};
}

core::Result<ChunkBuilt, ChunkRelease> ChunkSource::end_owned_life_(OwnedChunk chunk, std::uint32_t epoch) noexcept {
    ChunkView const view = chunk_records_.view();
    ChunkBuilt const built = ChunkVoucher::chunk_of(chunk);
    auto const meta = view.at(built);
    if (!holds_no_live_slot_(*meta, built)) return core::err(ChunkRelease::live_slots);
    NoLiveSlots const census = census_proof_(chunk.chunk());
    meta->set_owner(ChunkOwner::none);
    meta->set_decay_stamp(DecayStamp{std::uint64_t{epoch}});
    window_.write_owner_(chunk.chunk(), ChunkOwner::none);
    resume_record_lease<ChunkOwned>(detail::RecordLeaseKey{}, view, built)
        .to<ChunkDirty>(census)
        .park(detail::RecordLeaseKey{});
    // No block of the chunk is live, so a read of one is a read after its
    // end, and the sanitizer reports it until a take.
    os::poison_bytes(first_byte_of_chunk(window_.record(), chunk.chunk()), kChunkBytes);
    return built;
}

auto ChunkSource::dirty_generation_(std::uint32_t epoch) noexcept
    -> NodeStacks<ChunkMeta, ChunkRecordTag, dirty_link_()>& {
    return (epoch & 1U) == 0 ? dirty_even_ : dirty_odd_;
}

OwnedChunk ChunkSource::restart_chunk_(ChunkBuilt chunk, StackKind kind, ChunkOwner owner) noexcept {
    CRUCIBLE_FATAL_INVARIANT(owner != ChunkOwner::none && owner != ChunkOwner::span);
    ChunkView const view = chunk_records_.view();
    // The take ends the life of the chunk in the state of its stack.
    if (kind == StackKind::dirty) {
        resume_record_lease<ChunkDirty>(detail::RecordLeaseKey{}, view, chunk).end();
    } else {
        resume_record_lease<ChunkPurged>(detail::RecordLeaseKey{}, view, chunk).end();
    }
    auto const meta = view.at(chunk);
    clear_built_(*meta);
    meta->clear_empty_slabs();
    meta->set_role(ChunkRole::slabs);
    meta->set_free_units(UnitMap{});
    meta->set_purge_refusals(PurgeRefusals{});
    // The purge took the frames of a purged chunk, and a dirty chunk can hold
    // each of its frames (the page sets of foundation/alloc/Metadata.h).
    meta->set_unit_set(PageSet::aged, UnitBits{});
    meta->set_unit_set(PageSet::clean, kind == StackKind::purged ? kEachUnit : UnitBits{});
    meta->set_owner(owner);
    mint_record_lease<ChunkOwned>(detail::RecordLeaseKey{}, view, chunk).park(detail::RecordLeaseKey{});
    ChunkIndex const index{chunk.index().raw()};
    os::unpoison_bytes(first_byte_of_chunk(window_.record(), index), kChunkBytes);
    window_.write_owner_(index, owner);
    if (kind == StackKind::purged) process_held_memory.note_mapped(core::ByteCount{kChunkBytes});
    return mint_owned_(index);
}

core::Option<OwnedChunk> ChunkSource::take_from_(NodeStacks<ChunkMeta, ChunkRecordTag, dirty_link_()>& stack,
                                                 StackKind kind, os::NumaNodeId node, ChunkOwner owner) noexcept {
    core::Option<ChunkBuilt> popped = stack.pop(chunk_records_.view(), node);
    if (popped.is_none()) return core::none;
    return core::Option<OwnedChunk>::some(
        restart_chunk_(std::move(popped).expect("the test above found a chunk"), kind, owner));
}

core::Option<OwnedChunk> ChunkSource::take_from_other_(NodeStacks<ChunkMeta, ChunkRecordTag, dirty_link_()>& stack,
                                                       StackKind kind, os::NumaNodeId node, ChunkOwner owner) noexcept {
    core::Option<ChunkBuilt> popped = stack.pop_other(chunk_records_.view(), node);
    if (popped.is_none()) return core::none;
    return core::Option<OwnedChunk>::some(
        restart_chunk_(std::move(popped).expect("the test above found a chunk"), kind, owner));
}

void ChunkSource::count_take_beside_a_step_() noexcept {
    std::uint64_t const word = purging_.load_acquire();
    // A word of another fork epoch is a step that a fork stopped, and no step of
    // this process.
    if (word != 0 && word == purge_mark_()) static_cast<void>(takes_beside_a_step_.fetch_add_acq_rel(1));
}

core::Option<OwnedChunk> ChunkSource::take_dirty_chunk(os::NumaNodeId node, ChunkOwner owner) noexcept {
    count_take_beside_a_step_();
    std::uint32_t const epoch = dirty_epoch_.load_acquire();
    core::Option<OwnedChunk> current = take_from_(dirty_generation_(epoch), StackKind::dirty, node, owner);
    if (current.is_some()) return current;
    core::Option<OwnedChunk> older = take_from_(dirty_generation_(epoch + 1), StackKind::dirty, node, owner);
    if (older.is_some()) return older;
    return take_from_(purged_chunks_, StackKind::purged, node, owner);
}

core::Option<OwnedChunk> ChunkSource::take_dirty_chunk_of_other_node(os::NumaNodeId node, ChunkOwner owner) noexcept {
    std::uint32_t const epoch = dirty_epoch_.load_acquire();
    core::Option<OwnedChunk> current = take_from_other_(dirty_generation_(epoch), StackKind::dirty, node, owner);
    if (current.is_some()) return current;
    core::Option<OwnedChunk> older = take_from_other_(dirty_generation_(epoch + 1), StackKind::dirty, node, owner);
    if (older.is_some()) return older;
    return take_from_other_(purged_chunks_, StackKind::purged, node, owner);
}

core::Option<core::View<std::uint8_t>> ChunkSource::bytes_of_chunk_(OwnedChunk chunk) noexcept {
    core::Option<os::CommittedRange> extent = committed_extent_of_(chunk.chunk());
    if (extent.is_none()) return core::none;
    std::size_t const offset = std::size_t{chunk.chunk().raw()} << kChunkShift;
    core::Option<os::CommittedRange> part =
        window_.window_.part_of(std::move(extent).expect("the test above found the range of the extent"),
                                start_at(core::ByteCount{offset}), core::ByteCount{kChunkBytes});
    if (part.is_none()) return core::none;
    return core::Option<core::View<std::uint8_t>>::some(
        window_.window_.bytes_of(std::move(part).expect("the test above found the part")));
}

bool ChunkSource::return_pages(FreePages const& pages) noexcept {
    return decommit_range_(pages.chunk(), core::ByteCount{pages.first().raw() << kPageShift},
                           core::ByteCount{std::size_t{pages.count()} << kPageShift});
}

bool ChunkSource::decommit_range_(ChunkIndex chunk, core::ByteCount offset, core::ByteCount bytes) noexcept {
    core::Option<os::CommittedRange> extent = committed_extent_of_(chunk);
    if (extent.is_none()) return false;
    std::size_t const start = (std::size_t{chunk.raw()} << kChunkShift) + offset.raw();
    core::Option<os::CommittedRange> run =
        window_.window_.part_of(std::move(extent).expect("the test above found the range of the extent"),
                                start_at(core::ByteCount{start}), bytes);
    if (run.is_none()) return false;
    return window_.window_.decommit(std::move(run).expect("the test above found the run"), os::PurgeKind::dont_need)
        .is_ok();
}

ChunkSource::BatchEnd ChunkSource::purge_batch_(NodeStacks<ChunkMeta, ChunkRecordTag, dirty_link_()>& older,
                                                NodeStacks<ChunkMeta, ChunkRecordTag, dirty_link_()>& current,
                                                os::NumaNodeId node, std::uint32_t epoch, PurgeCensus& census,
                                                std::size_t& runs_left, PurgedChain& chain) noexcept {
    using Position = core::Index<kPurgeBatch>;
    ChunkView const view = chunk_records_.view();
    // The chunks of the batch in the order of their pops, which is the order of the
    // takes, and the place where each one goes at the end.
    core::FixedList<ChunkBuilt, kPurgeBatch> popped{};
    core::FixedArray<BatchPlace, kPurgeBatch> places{};
    auto const chunk_at = [&popped](Position position) noexcept -> ChunkBuilt {
        return *popped.get(position.raw()).expect("a position of the batch holds a chunk");
    };
    // The positions of the chunks to give back, in the order of the index of their
    // chunks as the batch fills.
    core::FixedList<Position, kPurgeBatch> batch{};
    while (popped.size() < kPurgeBatch) {
        core::Option<ChunkBuilt> top = older.pop(view, node);
        if (top.is_none()) break;
        ChunkBuilt const chunk = std::move(top).expect("the test above found a chunk");
        Position const position = popped.append(chunk).expect("the loop above stops at a full batch");
        // A chunk whose decommit the kernel refused waits out its back-off
        // on the current generation, with no call.  The flips since its stamp
        // wrap with the epoch.
        auto const meta = view.at(chunk);
        std::uint32_t const stamp =
            core::wrapping_narrow<std::uint32_t>(static_cast<std::uint64_t>(meta->decay_stamp()));
        if (epoch - stamp < backoff_flips(meta->purge_refusals())) {
            census.deferred_chunks = core::ElementCount{census.deferred_chunks.raw() + 1};
            places.set(position, BatchPlace::current);
            continue;
        }
        std::size_t rank = 0;
        while (rank < batch.size()
               && chunk_at(*batch.get(rank).expect("a rank below the size holds a position")).index().raw()
                      < chunk.index().raw()) {
            ++rank;
        }
        batch.insert(Position::check(rank).expect("a rank of a batch that is not full"), position)
            .expect("the loop above stops at a full batch");
    }
    std::size_t const count = batch.size();
    auto const index_at = [&batch, &chunk_at](std::size_t rank) noexcept {
        return chunk_at(*batch.get(rank).expect("a rank below the count holds a position")).index().raw();
    };
    std::size_t start = 0;
    while (start < count && runs_left > 0) {
        std::uint32_t const first = index_at(start);
        std::size_t length = 1;
        while (start + length < count && index_at(start + length) == first + length) {
            ++length;
        }
        --runs_left;
        bool const is_returned =
            decommit_range_(ChunkIndex{first}, core::ByteCount{0}, core::ByteCount{length * kChunkBytes});
        if (is_returned) {
            process_held_memory.note_returned(core::ByteCount{length * kChunkBytes});
            census.runs = core::ElementCount{census.runs.raw() + 1};
            census.purged_chunks = core::ElementCount{census.purged_chunks.raw() + length};
        } else {
            census.refused_runs = core::ElementCount{census.refused_runs.raw() + 1};
            census.refused_chunks = core::ElementCount{census.refused_chunks.raw() + length};
            static_cast<void>(refused_decommits_.fetch_add_acq_rel(1));
        }
        for (std::size_t rank = start; rank < start + length; ++rank) {
            Position const position = *batch.get(rank).expect("a rank below the count holds a position");
            ChunkBuilt const chunk = chunk_at(position);
            auto const meta = view.at(chunk);
            places.set(position, is_returned ? BatchPlace::purged : BatchPlace::current);
            if (is_returned) {
                meta->set_purge_refusals(PurgeRefusals{});
                resume_record_lease<ChunkDirty>(detail::RecordLeaseKey{}, view, chunk)
                    .to<ChunkPurged>(pages_proof_(ChunkIndex{chunk.index().raw()}))
                    .park(detail::RecordLeaseKey{});
            } else {
                // The refusal stamps the epoch, so the back-off counts its
                // flips from now.
                meta->set_decay_stamp(DecayStamp{std::uint64_t{epoch}});
                meta->set_purge_refusals(refused_once_more(meta->purge_refusals()));
            }
        }
        start += length;
    }
    // Each chunk goes to its place in the order of the takes.  A chain keeps the
    // order of its links, and a stack gives the last push first, so the pushes run
    // from the last pop to the first one.  A chunk that the bound did not reach has
    // the place older, so a later step takes it.
    std::size_t const popped_count = popped.size();
    for (std::size_t raw = 0; raw < popped_count; ++raw) {
        Position const position = Position::check(raw).expect("a position below the count of the pops");
        if (places.at(position) != BatchPlace::purged) continue;
        ChunkBuilt const chunk = chunk_at(position);
        for (ChunkBuilt const before : chain.last) {
            NodeStacks<ChunkMeta, ChunkRecordTag, dirty_link_()>::link_next(view, before, chunk);
        }
        if (chain.first.is_none()) chain.first = core::Option<ChunkBuilt>::some(chunk);
        chain.last = core::Option<ChunkBuilt>::some(chunk);
    }
    for (std::size_t left = popped_count; left > 0; --left) {
        Position const position = Position::check(left - 1).expect("a position below the count of the pops");
        BatchPlace const place = places.at(position);
        if (place == BatchPlace::purged) continue;
        (place == BatchPlace::older ? older : current).push(view, node, chunk_at(position));
    }
    if (start < count) return BatchEnd::bound_spent;
    return popped_count == kPurgeBatch ? BatchEnd::full : BatchEnd::emptied;
}

std::uint64_t ChunkSource::purge_mark_() noexcept { return os::current_fork_epoch().raw() + 1; }

PurgeStep ChunkSource::purge_step_() noexcept {
    // A word of this process is a second step at the same time.  A word of
    // another fork epoch is a step of a parent that the fork stopped, which
    // no thread of this process ends, so this step takes its place (the fork
    // rule of the dirty chunks).  The arm comes before the first mark, so each
    // fork raises the epoch of its child.
    arm_fork_epoch_of_source();
    std::uint64_t const mark = purge_mark_();
    if (purging_.exchange_acq_rel(mark) == mark) {
        core::fatal("foundation: two purges ran on one chunk source at one time.  The owner of the writer of the "
                    "purge must keep one purger of the source, such as with the singleton claim of the purger of "
                    "fixy/os/ChunkPurger.h");
    }
    std::uint32_t const epoch = dirty_epoch_.load_acquire();
    NodeStacks<ChunkMeta, ChunkRecordTag, dirty_link_()>& older = dirty_generation_(epoch + 1);
    NodeStacks<ChunkMeta, ChunkRecordTag, dirty_link_()>& current = dirty_generation_(epoch);
    PurgeStep step{};
    std::size_t runs_left = kPurgeRunsPerStep;
    bool is_carried = false;
    for (auto const index : core::IndexRange<os::kMaxNumaNodes>{}) {
        os::NumaNodeId const node{index};
        BatchEnd end = BatchEnd::full;
        PurgedChain chain{};
        while (end == BatchEnd::full) {
            // A spent bound before the next batch carries the rest, also when
            // the generation of the node happens to be empty.
            end = runs_left == 0 ? BatchEnd::bound_spent
                                 : purge_batch_(older, current, node, epoch, step.census, runs_left, chain);
        }
        // One push for the node, so its chunks keep the order of the takes over all
        // of its batches.
        if (chain.first.is_some()) {
            purged_chunks_.push_chain(chunk_records_.view(), node,
                                      std::move(chain.first).expect("the test above found a chunk"),
                                      std::move(chain.last).expect("the first chunk of a chain set both"));
        }
        if (end == BatchEnd::bound_spent) {
            is_carried = true;
            break;
        }
    }
    if (!is_carried) {
        static_cast<void>(dirty_epoch_.fetch_add_acq_rel(1));
        step.progress = PurgeProgress::flipped;
    } else {
        static_cast<void>(carried_steps_.fetch_add_acq_rel(1));
    }
    purging_.store_release(0);
    return step;
}

void detail::publish_host_window_(WindowRecord record, WindowTable& table) noexcept {
    CRUCIBLE_FATAL_INVARIANT(!record.is_empty());
    CRUCIBLE_FATAL_INVARIANT(table.host().is_empty());
    detail::WindowRecordDoor::place(table, kHostWindow, record);
}

core::Result<WindowSlot, WindowTableError> detail::publish_device_window_(WindowRecord record,
                                                                          WindowTable& table) noexcept {
    CRUCIBLE_FATAL_INVARIANT(!record.is_empty());
    for (WindowSlot const slot : core::IndexRange<kWindowSlots>{}) {
        if (slot == kHostWindow || !table.record(slot).is_empty()) continue;
        detail::WindowRecordDoor::place(table, slot, record);
        return slot;
    }
    return core::err(WindowTableError::table_full);
}

}  // namespace foundation::alloc
