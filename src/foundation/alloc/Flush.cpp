// The bodies of the flush of a heap of the allocator of the base (the fast
// paths of foundation/alloc/HeapState.h): the flush of a full bin, the
// give-back of a run of blocks to their slabs with each check, the give-back
// of large runs to their chunks, and the flush of each bin of the testing
// door.  This file holds no variable.
//
// Give-back of a run
//   A flush gives back the older half of a bin, and the blocks of a half
//   usually lie in one slab and in few words of its bitmap.  So the give-back
//   takes the blocks one slab at a time, as the flush of a thread cache of
//   jemalloc takes them one slab at a time (tcache_bin_flush_impl, by recall).
//   One pass takes the slab of the first block of the run, gives back each
//   block of that slab, and keeps each block of another slab for the next
//   pass, at the front of the run.  In a pass the open word of the bitmap
//   stays in a register while the blocks stay in that word.  A pass reads and
//   writes the summary, the free count and the place in a slab heap of its
//   slab one time.  So a run of n blocks in one slab writes each word of the
//   bitmap one time, and costs no chain through memory for each block.
//
//   The checks of the chunk and of the class read the slab of a pass, so they
//   run one time for each slab.  A release of the erased path gives a raw
//   word (the types of the typed door forbid each bad release, design 12), so
//   three checks run for each block.  One compare of the offset of the block
//   in the slab of the pass with the end of its last slot holds the checks of
//   the window and of the slab, and only a block that fails it takes the
//   branch that keeps it for a later pass or ends the process.  Then one
//   multiply gives the slot, and the low word of the same product checks the
//   first byte of a slot (the slot of an offset of
//   foundation/alloc/Metadata.h).  One test of the bit finds a second
//   release.  A second release of one block in one run sets the bit of
//   the open word, or of a word that an earlier step of the pass wrote, so the
//   next test of the bit finds it.  Complexity: O(n k) for n blocks in k
//   slabs, at most 128 times 128 for one bin.
//
//   A bin with no erased mark holds only blocks of the local release, whose
//   type proves the first byte of a slot and one release (the erased mark of
//   foundation/alloc/HeapState.h).  Its give-back runs the instance
//   each_slab, with no multiply check of the slot start and no test of the
//   bit before it sets it.  The checks of the window, the chunk and the
//   class of each slab stay, and so does the compare that finds the end of a
//   slab, because the pass needs it.

#include <foundation/alloc/HeapState.h>

#include <foundation/Platform.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Records.h>
#include <foundation/alloc/SlabHeap.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Report.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::alloc {

namespace {

// The facts of a bad release that a fatal text names: the block, the heap
// that took it, and the class of the release.
struct BadRelease final {
    AddressWord block{};
    ChunkOwner heap{ChunkOwner::none};
    SizeClass size_class;
};

[[nodiscard]] std::uint64_t address_of(BadRelease const& release) noexcept {
    return static_cast<std::uint64_t>(release.block);
}

[[nodiscard]] std::uint32_t heap_of(BadRelease const& release) noexcept {
    return std::uint32_t{static_cast<std::uint16_t>(release.heap)};
}

// The unit 0 of a chunk: the record of a medium slab.
constexpr UnitIndex kFirstUnit{core::StaticIndex<0>{}};

[[nodiscard]] std::uint32_t class_value_of(SizeClass size_class) noexcept { return std::uint32_t{size_class.number}; }

// The number of the class of a record, or zero for a record with no class.
[[nodiscard]] std::uint32_t class_value_of(core::Option<SizeClass> size_class) noexcept {
    for (SizeClass const known : size_class) {
        return class_value_of(known);
    }
    return 0;
}

// The fatal texts of a give-back, out of its loop (the give-back of a run).
[[noreturn]] CRUCIBLE_COLD void die_outside_window(BadRelease release) noexcept {
    core::fatal("foundation: a release gave the address {} to the heap {}, and the address is outside the window of "
                "the heap",
                address_of(release), heap_of(release));
}

[[noreturn]] CRUCIBLE_COLD void die_foreign_chunk(BadRelease release, ChunkOwner owner) noexcept {
    core::fatal("foundation: a release gave the address {} to the heap {}, and its chunk has the owner {}.  A block "
                "goes home to the heap of its chunk, through the remote free",
                address_of(release), heap_of(release), std::uint32_t{static_cast<std::uint16_t>(owner)});
}

[[noreturn]] CRUCIBLE_COLD void die_other_class(BadRelease release, core::Option<SizeClass> slab_class) noexcept {
    core::fatal("foundation: a release gave the block at {} with the class {}, and its slab holds the class {}",
                address_of(release), class_value_of(release.size_class), class_value_of(slab_class));
}

[[noreturn]] CRUCIBLE_COLD void die_inside_slot(BadRelease release) noexcept {
    core::fatal("foundation: a release gave the address {}, which is not the first byte of a slot of its slab of the "
                "class {}",
                address_of(release), class_value_of(release.size_class));
}

[[noreturn]] CRUCIBLE_COLD void die_second_release(BadRelease release) noexcept {
    core::fatal("foundation: a second release of the block at {} of the class {}: its slot is free already, a double "
                "free",
                address_of(release), class_value_of(release.size_class));
}

}  // namespace

void HeapState::flush_(SizeClass size_class, AddressWord block, detail::ReleaseKind kind) noexcept {
    if (is_sentinel(*this)) {
        HeapState& heap = detail::claim_calling_heap_();
        if (kind == detail::ReleaseKind::erased) {
            heap.release(size_class, block);
        } else {
            heap.release_local_(size_class, block);
        }
        return;
    }
    // A child of a fork with no hook repairs before its first drain.
    detail::repair_after_fork_();
    count_slow_path_(core::Option<SizeClass>::some(size_class));
    // The envelopes of the inbox go back to their slabs first (the remote
    // free).  The drain wants no class, so no word goes to a bin.
    static_cast<void>(drain_linked_inbox_(core::none));
    Bin& bin = bins_[size_class.row().raw()];
    auto* const full_begin = __builtin_bit_cast(AddressWord*, bin.full_limit - detail::BinHead::mark_mask);
    auto* const empty_end = __builtin_bit_cast(AddressWord*, bin.empty_end);
    auto const capacity = static_cast<std::size_t>(empty_end - full_begin);
    std::size_t const given = capacity / 2;
    std::size_t const kept = capacity - given;
    detail::BlockChecks const checks = checks_of_(bin);
    give_back_marked_(checks, size_class, empty_end - given, core::ElementCount{given});
    // The newer half moves up to end at empty_end.  The run moves up, so the
    // copy starts at its last word.
    for (std::size_t index = kept; index-- > 0;) {
        full_begin[given + index] = full_begin[index];
    }
    AddressWord* const head = full_begin + given - 1;
    *head = block;
    // The newer half keeps each word of an erased release that it held, so
    // the mark stays, and an erased block sets it.
    bool const has_mark = checks == detail::BlockChecks::each_block || kind == detail::ReleaseKind::erased;
    bin.head = core::mint_marked_address<detail::BinHeadTag, detail::BinMark>(__builtin_bit_cast(std::uint64_t, head))
                   .expect("a word of a bin stack is 8 bytes, so its address has no mark bit")
                   .with_mark(has_mark ? detail::BinMark::erased : detail::BinMark::none);
}

void HeapState::shrink_idle_bins_() noexcept {
    for (SizeClassKey const key : core::IndexRange<kSizeClassCount>{}) {
        if (active_classes_.test(key)) continue;
        SizeClass const size_class = SizeClass::of_key(key);
        Bin& bin = bins_[size_class.row().raw()];
        auto* const top = __builtin_bit_cast(AddressWord*, bin.head.address());
        auto* const empty_end = __builtin_bit_cast(AddressWord*, bin.empty_end);
        std::size_t const count =
            core::narrow<std::size_t>(empty_end - top).expect("the top of a bin stack lies at or below its empty end");
        std::size_t const given = count / 2;
        if (given == 0) continue;
        // The older half lies next to empty_end, and it goes back with the
        // checks of the bin.  The newer half moves up to end at empty_end.
        // The run moves up, so the copy starts at its last word.
        give_back_marked_(checks_of_(bin), size_class, empty_end - given, core::ElementCount{given});
        std::size_t const kept = count - given;
        for (std::size_t index = kept; index-- > 0;) {
            top[given + index] = top[index];
        }
        // The kept half keeps each word of an erased release that it held,
        // so the mark stays as it is.
        bin.head = core::mint_marked_address<detail::BinHeadTag, detail::BinMark>(
                       __builtin_bit_cast(std::uint64_t, top + given))
                       .expect("a word of a bin stack is 8 bytes, so its address has no mark bit")
                       .with_mark(bin.head.mark());
    }
}

void HeapState::flush_bins() noexcept {
    if (is_sentinel(*this)) return;
    static_cast<void>(drain_linked_inbox_(core::none));
    for (SizeClassKey const key : core::IndexRange<kSizeClassCount>{}) {
        SizeClass const size_class = SizeClass::of_key(key);
        Bin& bin = bins_[size_class.row().raw()];
        auto* const top = __builtin_bit_cast(AddressWord*, bin.head.address());
        auto* const empty_end = __builtin_bit_cast(AddressWord*, bin.empty_end);
        auto const count = static_cast<std::size_t>(empty_end - top);
        if (count != 0) give_back_marked_(checks_of_(bin), size_class, top, core::ElementCount{count});
        // The bin is empty, and its head has no mark.
        bin.head = core::mint_marked_address<detail::BinHeadTag, detail::BinMark>(bin.empty_end)
                       .expect("the end of a bin stack is 8 bytes past a word, so it has no mark bit");
    }
}

namespace detail {

// The give-back of a run of the flush, with one instance for each set of
// checks of a block (the give-back of a run, and the erased mark).  Each
// instance is a function of its own, so test/shape/check_alloc_loops.py reads
// the loop of each.  foundation/alloc/HeapState.h declares the door, and
// HeapState befriends it.
struct GiveBackDoor {
    // Gives the count blocks of the class from first back to their slabs of
    // the heap, one slab at a time, and uses the words of the run as
    // scratch.  Complexity: O(n k) for n blocks in k slabs.
    template <BlockChecks Checks>
    [[gnu::noinline]] static void give_back_run_(HeapState& heap, SizeClass size_class, AddressWord* first,
                                                 core::ElementCount count) noexcept;
};

}  // namespace detail

void HeapState::give_back_marked_(detail::BlockChecks checks, SizeClass size_class, AddressWord* first,
                                  core::ElementCount count) noexcept {
    if (is_large_class(size_class)) {
        give_back_large_(size_class, first, count);
    } else if (checks == detail::BlockChecks::each_block) {
        detail::GiveBackDoor::give_back_run_<detail::BlockChecks::each_block>(*this, size_class, first, count);
    } else {
        detail::GiveBackDoor::give_back_run_<detail::BlockChecks::each_slab>(*this, size_class, first, count);
    }
}

template <detail::BlockChecks Checks>
void detail::GiveBackDoor::give_back_run_(HeapState& heap, SizeClass size_class, AddressWord* first,
                                          core::ElementCount count) noexcept {
    // A medium slab is the whole chunk: the record of its unit 0.
    bool const is_small = slab_kind_of(size_class) == SlabKind::small;
    std::uint32_t const unit_mask = is_small ? ~std::uint32_t{0} : ~(kUnitsPerChunk - 1);
    // A copy of the facts of the class and of the heap, so the loop keeps
    // them in registers.
    SlotFacts const facts = slot_facts_of(size_class);
    std::uint64_t const slot_bytes = facts.slot_bytes;
    std::uint64_t const slab_slots = facts.slab_slots;
    // The bytes from the first byte of a slab to the end of its last slot.
    std::uint64_t const slot_span = slab_slots * slot_bytes;
    auto const window_base = static_cast<std::uint64_t>(heap.window_base_);
    std::uint64_t const window_bytes = heap.window_bytes_;
    SlabView const records = heap.slab_records_;
    ChunkOwner const self = heap.self_;
    BiasedChunkMap const chunk_map = heap.chunk_map_;
    // The id of the heap, read one time out of the loops.  The sentinel
    // gives no block back, so the heap of a flush has an id.
    HeapId const self_id = heap_of(self).expect("a heap that gives blocks back has the entry of a heap");
    std::size_t remaining = count.raw();
    while (remaining != 0) {
        // The slab of the first block of the run is the slab of this pass.
        // Its chunk and its class have one check each.  The owner check of
        // the chunk gives the OwnedChunk, which names the built records of
        // the chunk (the owned chunk of foundation/alloc/ChunkMap.h).
        AddressWord const lead = first[0];
        std::uint64_t const lead_offset = static_cast<std::uint64_t>(lead) - window_base;
        if (lead_offset >= window_bytes) [[unlikely]] {
            die_outside_window(BadRelease{lead, self, size_class});
        }
        core::Option<OwnedChunk> owned = chunk_map.owned_chunk_of(lead, heap.window_base_, self_id);
        if (owned.is_none()) [[unlikely]] {
            die_foreign_chunk(BadRelease{lead, self, size_class}, chunk_map.owner_of(lead));
        }
        OwnedChunk const chunk = std::move(owned).expect("the test above found a chunk of the heap");
        UnitIndex const unit = is_small ? UnitIndex::mask(lead_offset >> kUnitShift) : kFirstUnit;
        // A unit with no built record holds no slab, so it holds no class.
        core::Option<SlabBuilt> built = ChunkVoucher::slab_of(heap.chunk_records_, ChunkVoucher::chunk_of(chunk), unit);
        if (built.is_none()) [[unlikely]] {
            die_other_class(BadRelease{lead, self, size_class}, core::none);
        }
        SlabBuilt const slab = std::move(built).expect("the test above found the record of the slab");
        // The index of the record of the slab: the index of its chunk times
        // kUnitsPerChunk plus its unit, the unit 0 for a medium slab.
        std::uint32_t const number = slab.index().raw();
        auto const meta = records.at(slab);
        if (!meta->holds_class(size_class)) [[unlikely]] {
            die_other_class(BadRelease{lead, self, size_class}, meta->size_class());
        }
        std::uint64_t const slab_address = window_base + (std::uint64_t{number} << kUnitShift);
        auto summary = static_cast<std::uint64_t>(meta->summary());
        // The word of the lead block is open first.  An offset in a slab lies
        // below the 64 KiB of a unit or the 2 MiB of a chunk of a medium slab,
        // so its slot is below 4096 and its word below 64 also before the
        // check of the slot.  mask() of such a word gives the word itself, and
        // each word of a slot below holds by the same bound.
        std::uint64_t const lead_in_slab = static_cast<std::uint64_t>(lead) - slab_address;
        BitmapWordIndex open = BitmapWordIndex::mask(slot_product(facts, core::ByteCount{lead_in_slab}).slot() >> 6);
        auto bits = static_cast<std::uint64_t>(meta->bitmap_word(open));
        std::size_t kept = 0;
        for (std::size_t index = 0; index < remaining; ++index) {
            AddressWord const block = first[index];
            // One compare holds three checks: the block lies in the window, in
            // the slab of the pass, and below the end of its last slot.
            std::uint64_t const in_slab = static_cast<std::uint64_t>(block) - slab_address;
            if (in_slab >= slot_span) [[unlikely]] {
                std::uint64_t const offset = static_cast<std::uint64_t>(block) - window_base;
                if (offset >= window_bytes) die_outside_window(BadRelease{block, self, size_class});
                if ((static_cast<std::uint32_t>(offset >> kUnitShift) & unit_mask) == number) {
                    die_inside_slot(BadRelease{block, self, size_class});
                }
                first[kept] = block;
                ++kept;
                continue;
            }
            SlotProduct const product = slot_product(facts, core::ByteCount{in_slab});
            if constexpr (Checks == BlockChecks::each_block) {
                if (!product.is_slot_start(facts)) [[unlikely]] {
                    die_inside_slot(BadRelease{block, self, size_class});
                }
            }
            std::uint64_t const slot = product.slot();
            // A word holds 64 slots, so the word changes at most one time in
            // 64 blocks of a run in the order of their slots.
            std::uint64_t const word = slot >> 6;
            if (word != open.raw()) [[unlikely]] {
                meta->set_bitmap_word(open, SlotBits{bits});
                summary |= std::uint64_t{1} << open.raw();
                open = BitmapWordIndex::mask(word);
                bits = static_cast<std::uint64_t>(meta->bitmap_word(open));
            }
            std::uint64_t const position = slot & 63;
            if constexpr (Checks == BlockChecks::each_block) {
                if (((bits >> position) & 1) != 0) [[unlikely]] {
                    die_second_release(BadRelease{block, self, size_class});
                }
            }
            bits |= std::uint64_t{1} << position;
        }
        std::size_t const given = remaining - kept;
        // Each word that the pass wrote holds a bit that the pass set.
        meta->set_bitmap_word(open, SlotBits{bits});
        summary |= std::uint64_t{1} << open.raw();
        meta->set_summary(SummaryBits{summary});
        std::uint16_t const free_before = meta->free_count().raw();
        // The free slots of a slab are at most its slots: a pass that gives
        // back more blocks than the slab has taken slots holds a second
        // release that the checks of the pass did not see.
        std::uint64_t const free_sum = std::uint64_t{free_before} + given;
        CRUCIBLE_FATAL_INVARIANT(free_sum <= slab_slots);
        std::uint16_t const free_after =
            core::narrow<std::uint16_t>(free_sum).expect("the slots of a slab fit the free count");
        meta->set_free_count(SlabSlotCount{free_after});
        // A full slab is in no slab heap: the take of its last free slot was
        // an earlier call, so the record mint proves it detached here.
        SlabHeap& partial = heap.partial_.heaps[size_class.row().raw()];
        if (free_after == slab_slots) {
            DetachedSlab detached =
                free_before != 0 ? partial.remove(records, slab) : SlabHeap::prove_detached(records, slab);
            SlabHeap& empties = is_small ? heap.empty_small_ : heap.empty_medium_;
            empties.insert(records, std::move(detached));
        } else if (free_before == 0) {
            partial.insert(records, SlabHeap::prove_detached(records, slab));
        }
        remaining = kept;
    }
}

void HeapState::give_back_large_(SizeClass size_class, AddressWord* first, core::ElementCount count) noexcept {
    std::uint32_t const units = large_run_units(size_class);
    auto const window_base = static_cast<std::uint64_t>(window_base_);
    HeapId const self_id = heap_of(self_).expect("a heap that gives blocks back has the entry of a heap");
    for (std::size_t index = 0; index < count.raw(); ++index) {
        AddressWord const block = first[index];
        BadRelease const release{block, self_, size_class};
        std::uint64_t const offset = static_cast<std::uint64_t>(block) - window_base;
        if (offset >= window_bytes_) [[unlikely]] {
            die_outside_window(release);
        }
        core::Option<OwnedChunk> owned = chunk_map_.owned_chunk_of(block, window_base_, self_id);
        if (owned.is_none()) [[unlikely]] {
            die_foreign_chunk(release, chunk_map_.owner_of(block));
        }
        OwnedChunk const chunk = std::move(owned).expect("the test above found a chunk of the heap");
        // A run starts at the first byte of a unit.
        if ((offset & ((std::uint64_t{1} << kUnitShift) - 1)) != 0) [[unlikely]] {
            die_inside_slot(release);
        }
        UnitIndex const start = UnitIndex::mask(offset >> kUnitShift);
        ChunkBuilt const chunk_built = ChunkVoucher::chunk_of(chunk);
        // A unit with no built record holds no run, so it holds no class.
        core::Option<SlabBuilt> built = ChunkVoucher::slab_of(chunk_records_, chunk_built, start);
        if (built.is_none()) [[unlikely]] {
            die_other_class(release, core::none);
        }
        auto const run = slab_records_.at(std::move(built).expect("the test above found the record of the run"));
        auto const record = chunk_records_.at(chunk_built);
        ChunkRole const role = record->role();
        UnitMap const before = record->free_units();
        if (!run->holds_class(size_class)) [[unlikely]] {
            // No class at a free unit of a chunk of large runs names a run that
            // a release gave back already.
            bool const is_free_run = run->size_class().is_none() && role == ChunkRole::large_runs
                                  && ((static_cast<std::uint32_t>(before) >> start.raw()) & 1U) != 0;
            if (is_free_run) die_second_release(release);
            die_other_class(release, run->size_class());
        }
        // The class of the run names a live run of this chunk of large runs,
        // so each of its units is taken.  The records are metadata in memory,
        // so the check runs for each run.
        std::uint32_t const bits = run_bits(start, units);
        CRUCIBLE_FATAL_INVARIANT(role == ChunkRole::large_runs);
        CRUCIBLE_FATAL_INVARIANT((static_cast<std::uint32_t>(before) & bits) == 0);
        run->clear_size_class();
        UnitMap const after{static_cast<std::uint32_t>(before) | bits};
        record->set_free_units(after);
        file_large_chunk_(ChunkVoucher::slab_of(chunk_records_, chunk_built, kFirstUnit)
                              .expect("a chunk of large runs has the record of each unit built"),
                          before, after);
    }
}

}  // namespace foundation::alloc
