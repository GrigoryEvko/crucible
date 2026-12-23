// The bodies of the flush of a heap of the allocator of the base (the refill
// and the flush of foundation/alloc/HeapState.h): the flush of a full bin, the
// give-back of a run of blocks to their slabs with each check, the give-back
// of large runs to their chunks, and the flush of each bin of the testing
// door.  This file holds no variable.
//
// Give-back of a run
//   A flush gives back the older half of a bin in one walk of its blocks.  Two
//   forms of the walk give the same result, and the first eight blocks choose
//   the form (kLookedBlocks).
//
//   Stretches  the form for blocks that follow each other in one slab, as a
//              program releases them in the order of its allocations.  The walk
//              opens the slab of a block and stays in it to the first block of
//              another slab.  The open word of the bitmap stays in a register
//              while the blocks stay in that word.  A stretch reads and writes
//              the summary, the free count and the place in a slab heap one
//              time.  So a stretch writes each word of the bitmap one time, and
//              costs no chain through memory for each block.
//   Steps      the form for blocks that lie in many slabs.  Each block opens its
//              slab and writes its records.  No branch depends on the slab, so a
//              random order of the slabs costs no mispredict.
//   The steps serve a run of which at least half of the looked blocks change the
//   slab.  A wrong choice costs time and changes no result.
//
//   The checks of the window, of the chunk and of the class run each time that a
//   walk opens a slab.  A release of the erased path gives a raw word (the types
//   of the typed door forbid each bad release, design 12), so the other checks
//   run for each block.  In a stretch, one compare of the offset of the block in
//   the slab with the end of its last slot ends the stretch, and the checks of
//   the next stretch decide what the block is.  Then one multiply gives the
//   slot, and the low word of the same product checks the first byte of a slot
//   (the slot of an offset of foundation/alloc/Metadata.h).  One test of the bit
//   finds a second release.  A second release of one block in one run finds the
//   bit that the first one set, in the open word or in the bitmap.  Complexity:
//   O(n) for n blocks, and the moves of the slab heaps.
//
//   A bin with no erased mark holds only blocks of the local release, whose
//   type proves the first byte of a slot and one release (the erased mark of
//   foundation/alloc/HeapFront.h).  Its give-back runs the instance
//   each_slab, with no multiply check of the slot start and no test of the
//   bit before it sets it.  The checks of the window, the chunk and the
//   class of each slab stay, and so does the compare that finds the end of a
//   slab, because each walk needs it.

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

void HeapFront::flush_(SizeClass size_class, AddressWord block, detail::ReleaseKind kind) noexcept {
    if (is_sentinel(*this)) {
        HeapFront& front = detail::claim_calling_heap_().front_;
        if (kind == detail::ReleaseKind::erased) {
            front.release(size_class, block);
        } else {
            front.release_local_(size_class, block);
        }
        return;
    }
    HeapState::behind(*this).flush_bin_(size_class, block, kind);
}

void HeapState::flush_bin_(SizeClass size_class, AddressWord block, detail::ReleaseKind kind) noexcept {
    // A child of a fork with no hook repairs before its first drain.
    detail::repair_after_fork_();
    count_slow_path_(core::Option<SizeClass>::some(size_class));
    // The envelopes of the inbox go to the lists of their classes, so the inbox
    // stays short for the next refill (the waiting envelopes).
    static_cast<void>(sort_linked_inbox_(core::none));
    HeapFront::Bin& bin = front_.bins_[size_class.row().raw()];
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
        HeapFront::Bin& bin = front_.bins_[size_class.row().raw()];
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
    give_back_all_waiting_();
    for (SizeClassKey const key : core::IndexRange<kSizeClassCount>{}) {
        SizeClass const size_class = SizeClass::of_key(key);
        HeapFront::Bin& bin = front_.bins_[size_class.row().raw()];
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

// The two walks of the give-back of a run, with one instance of each for each
// set of checks of a block (the give-back of a run, and the erased mark).  Each
// instance is a function of its own, so test/shape/check_alloc_loops.py reads
// the loop of each instance of the stretches.  foundation/alloc/HeapState.h
// declares the door, and HeapState befriends it.
struct GiveBackDoor {
    // Gives the count blocks of the class from first back to their slabs of the
    // heap, through the walk that the first blocks choose.  Complexity: O(n) for
    // n blocks.
    template <BlockChecks Checks>
    [[gnu::always_inline]] static inline void
    give_back_run(HeapState& heap, SizeClass size_class, AddressWord const* first, core::ElementCount count) noexcept {
        if (is_scattered(size_class, first, count.raw())) {
            give_back_steps_<Checks>(heap, size_class, first, count.raw());
        } else {
            give_back_stretches_<Checks>(heap, size_class, first, count.raw());
        }
    }

private:
    // The blocks at the start of a run whose slabs choose the walk.
    static constexpr std::size_t kLookedBlocks = 8;

    struct RunFacts;

    // True when at least half of the looked blocks lie in another slab than the
    // block before them.  Complexity: O(kLookedBlocks).
    [[nodiscard, gnu::always_inline]] static inline bool is_scattered(SizeClass size_class, AddressWord const* first,
                                                                      std::size_t count) noexcept;

    template <BlockChecks Checks>
    [[gnu::noinline]] static void give_back_stretches_(HeapState& heap, SizeClass size_class, AddressWord const* first,
                                                       std::size_t count) noexcept;
    template <BlockChecks Checks>
    [[gnu::noinline]] static void give_back_steps_(HeapState& heap, SizeClass size_class, AddressWord const* first,
                                                   std::size_t count) noexcept;

    // Counts GIVEN more free slots of the slab, and moves the slab to the slab
    // heap of its state.  Complexity: O(1), and O(log n) amortized for a move.
    [[gnu::always_inline]] static inline void add_free_slots_(HeapState& heap, RunFacts const& facts, SlabBuilt slab,
                                                              std::uint64_t given) noexcept;
};

}  // namespace detail

void HeapState::give_back_marked_(detail::BlockChecks checks, SizeClass size_class, AddressWord const* first,
                                  core::ElementCount count) noexcept {
    if (is_large_class(size_class)) {
        give_back_large_(size_class, first, count);
    } else if (checks == detail::BlockChecks::each_block) {
        detail::GiveBackDoor::give_back_run<detail::BlockChecks::each_block>(*this, size_class, first, count);
    } else {
        detail::GiveBackDoor::give_back_run<detail::BlockChecks::each_slab>(*this, size_class, first, count);
    }
}

// The facts of a run that the loops of a walk keep in registers: the facts of
// the class and copies of the facts of the heap.
struct detail::GiveBackDoor::RunFacts final {
    SizeClass size_class;
    SlotFacts slots;
    // A medium slab is the whole chunk: the record of its unit 0.
    bool is_small;
    // The bytes from the first byte of a slab to the end of its last slot.
    std::uint64_t slot_span;
    std::uint64_t window_base;
    std::uint64_t window_bytes;
    SlabView slab_records;
    ChunkView chunk_records;
    BiasedChunkMap chunk_map;
    ChunkOwner self;
    HeapId self_id;

    // The facts of a run of blocks of the class of the heap.  The sentinel gives
    // no block back, so the heap has an id.
    [[nodiscard, gnu::always_inline]] static inline RunFacts of(HeapState const& heap, SizeClass size_class) noexcept {
        SlotFacts const slots = slot_facts_of(size_class);
        return RunFacts{
            .size_class = size_class,
            .slots = slots,
            .is_small = slab_kind_of(size_class) == SlabKind::small,
            .slot_span = std::uint64_t{slots.slab_slots} * slots.slot_bytes,
            .window_base = static_cast<std::uint64_t>(heap.front_.window_base_),
            .window_bytes = heap.front_.window_bytes_,
            .slab_records = heap.slab_records_,
            .chunk_records = heap.chunk_records_,
            .chunk_map = heap.chunk_map(),
            .self = heap.self(),
            .self_id = heap_of(heap.self()).expect("a heap that gives blocks back has the entry of a heap"),
        };
    }

    // The slab of a block, with the checks of the window, of the owner of the
    // chunk and of the class.  A block that fails one ends the process.
    // Complexity: O(1).
    [[nodiscard, gnu::always_inline]] inline SlabBuilt slab_of(AddressWord block) const noexcept {
        std::uint64_t const offset = static_cast<std::uint64_t>(block) - window_base;
        if (offset >= window_bytes) [[unlikely]] {
            die_outside_window(BadRelease{block, self, size_class});
        }
        // The owner check of the chunk gives the OwnedChunk, which names the
        // built records of the chunk (the owned chunk of
        // foundation/alloc/ChunkMap.h).
        core::Option<OwnedChunk> owned = OwnedChunk::check(chunk_map, block, AddressWord{window_base}, self_id);
        if (owned.is_none()) [[unlikely]] {
            die_foreign_chunk(BadRelease{block, self, size_class}, chunk_map.owner_of(block));
        }
        OwnedChunk const chunk = std::move(owned).expect("the test above found a chunk of the heap");
        UnitIndex const unit = is_small ? UnitIndex::mask(offset >> kUnitShift) : kFirstUnit;
        // A unit with no built record holds no slab, so it holds no class.
        core::Option<SlabBuilt> built = ChunkVoucher::slab_of(chunk_records, ChunkVoucher::chunk_of(chunk), unit);
        if (built.is_none()) [[unlikely]] {
            die_other_class(BadRelease{block, self, size_class}, core::none);
        }
        SlabBuilt const slab = std::move(built).expect("the test above found the record of the slab");
        auto const meta = slab_records.at(slab);
        if (!meta->holds_class(size_class)) [[unlikely]] {
            die_other_class(BadRelease{block, self, size_class}, meta->size_class());
        }
        return slab;
    }

    // The first byte of a slab.  The index of its record is the index of its
    // chunk times kUnitsPerChunk plus its unit, the unit 0 for a medium slab.
    [[nodiscard, gnu::always_inline]] inline std::uint64_t first_byte_of(SlabBuilt slab) const noexcept {
        return window_base + (std::uint64_t{slab.index().raw()} << kUnitShift);
    }

    // The slot of a block at an offset in its slab.  An offset past the last
    // slot ends the process, and with each_block, so does an offset that is no
    // first byte of a slot.  A slab has at most 4096 slots, so the word of a slot
    // is below kSlabBitmapWords, and mask() of it gives the word itself.
    template <BlockChecks Checks>
    [[nodiscard, gnu::always_inline]] inline std::uint64_t slot_at(AddressWord block,
                                                                   std::uint64_t in_slab) const noexcept {
        if (in_slab >= slot_span) [[unlikely]] {
            die_inside_slot(BadRelease{block, self, size_class});
        }
        SlotProduct const product = slot_product(slots, core::ByteCount{in_slab});
        if constexpr (Checks == BlockChecks::each_block) {
            if (!product.is_slot_start(slots)) [[unlikely]] {
                die_inside_slot(BadRelease{block, self, size_class});
            }
        }
        return product.slot();
    }

    // The word of a bitmap after the slot is free.  With each_block, a slot that
    // is free already ends the process.
    template <BlockChecks Checks>
    [[nodiscard, gnu::always_inline]] inline std::uint64_t with_free_slot(std::uint64_t bits, AddressWord block,
                                                                          std::uint64_t slot) const noexcept {
        std::uint64_t const bit = std::uint64_t{1} << (slot & 63);
        if constexpr (Checks == BlockChecks::each_block) {
            if ((bits & bit) != 0) [[unlikely]] {
                die_second_release(BadRelease{block, self, size_class});
            }
        }
        return bits | bit;
    }
};

bool detail::GiveBackDoor::is_scattered(SizeClass size_class, AddressWord const* first, std::size_t count) noexcept {
    std::uint32_t const slab_shift = slab_kind_of(size_class) == SlabKind::small ? kUnitShift : kChunkShift;
    std::size_t const looked = count < kLookedBlocks ? count : kLookedBlocks;
    std::size_t changes = 0;
    // The window starts at a whole count of chunks, so two addresses with the
    // same bits above the shift lie in one slab.
    for (std::size_t index = 1; index < looked; ++index) {
        std::uint64_t const change =
            static_cast<std::uint64_t>(first[index]) ^ static_cast<std::uint64_t>(first[index - 1]);
        changes += static_cast<std::size_t>((change >> slab_shift) != 0);
    }
    return changes * 2 >= kLookedBlocks;
}

void detail::GiveBackDoor::add_free_slots_(HeapState& heap, RunFacts const& facts, SlabBuilt slab,
                                           std::uint64_t given) noexcept {
    SlabView const records = facts.slab_records;
    auto const meta = records.at(slab);
    std::uint64_t const slab_slots = facts.slots.slab_slots;
    std::uint16_t const free_before = meta->free_count().raw();
    // The free slots of a slab are at most its slots: a give-back of more blocks
    // than the slab has taken slots holds a second release that the checks of
    // the blocks did not see.
    std::uint64_t const free_sum = std::uint64_t{free_before} + given;
    CRUCIBLE_FATAL_INVARIANT(free_sum <= slab_slots);
    std::uint16_t const free_after =
        core::narrow<std::uint16_t>(free_sum).expect("the slots of a slab fit the free count");
    meta->set_free_count(SlabSlotCount{free_after});
    // A full slab is in no slab heap: the take of its last free slot was an
    // earlier call, so the record mint proves it detached here.
    SlabHeap& partial = heap.partial_.heaps[facts.size_class.row().raw()];
    if (free_after == slab_slots) [[unlikely]] {
        DetachedSlab detached =
            free_before != 0 ? partial.remove(records, slab) : SlabHeap::prove_detached(records, slab);
        SlabHeap& empties = facts.is_small ? heap.empty_small_ : heap.empty_medium_;
        empties.insert(records, std::move(detached));
    } else if (free_before == 0) [[unlikely]] {
        partial.insert(records, SlabHeap::prove_detached(records, slab));
    }
}

template <detail::BlockChecks Checks>
void detail::GiveBackDoor::give_back_stretches_(HeapState& heap, SizeClass size_class, AddressWord const* first,
                                                std::size_t count) noexcept {
    RunFacts const facts = RunFacts::of(heap, size_class);
    std::size_t index = 0;
    while (index != count) {
        SlabBuilt const slab = facts.slab_of(first[index]);
        auto const meta = facts.slab_records.at(slab);
        std::uint64_t const slab_address = facts.first_byte_of(slab);
        AddressWord block = first[index];
        std::uint64_t slot = facts.slot_at<Checks>(block, static_cast<std::uint64_t>(block) - slab_address);
        BitmapWordIndex open = BitmapWordIndex::mask(slot >> 6);
        auto bits = static_cast<std::uint64_t>(meta->bitmap_word(open));
        auto summary = static_cast<std::uint64_t>(meta->summary());
        std::size_t const begin = index;
        for (;;) {
            bits = facts.with_free_slot<Checks>(bits, block, slot);
            ++index;
            if (index == count) break;
            // One compare ends the stretch: the next block lies outside the slots
            // of this slab.  The checks of its own stretch decide what it is.
            block = first[index];
            std::uint64_t const in_slab = static_cast<std::uint64_t>(block) - slab_address;
            if (in_slab >= facts.slot_span) break;
            slot = facts.slot_at<Checks>(block, in_slab);
            // A word holds 64 slots, so the word changes at most one time in 64
            // blocks in the order of their slots.
            std::uint64_t const word = slot >> 6;
            if (word != open.raw()) [[unlikely]] {
                meta->set_bitmap_word(open, SlotBits{bits});
                summary |= std::uint64_t{1} << open.raw();
                open = BitmapWordIndex::mask(word);
                bits = static_cast<std::uint64_t>(meta->bitmap_word(open));
            }
        }
        // Each word that the stretch wrote holds a bit that the stretch set.
        meta->set_bitmap_word(open, SlotBits{bits});
        meta->set_summary(SummaryBits{summary | (std::uint64_t{1} << open.raw())});
        add_free_slots_(heap, facts, slab, index - begin);
    }
}

template <detail::BlockChecks Checks>
void detail::GiveBackDoor::give_back_steps_(HeapState& heap, SizeClass size_class, AddressWord const* first,
                                            std::size_t count) noexcept {
    RunFacts const facts = RunFacts::of(heap, size_class);
    for (std::size_t index = 0; index < count; ++index) {
        AddressWord const block = first[index];
        SlabBuilt const slab = facts.slab_of(block);
        auto const meta = facts.slab_records.at(slab);
        std::uint64_t const in_slab = static_cast<std::uint64_t>(block) - facts.first_byte_of(slab);
        std::uint64_t const slot = facts.slot_at<Checks>(block, in_slab);
        BitmapWordIndex const word = BitmapWordIndex::mask(slot >> 6);
        auto const bits = static_cast<std::uint64_t>(meta->bitmap_word(word));
        meta->set_bitmap_word(word, SlotBits{facts.with_free_slot<Checks>(bits, block, slot)});
        auto const summary = static_cast<std::uint64_t>(meta->summary());
        meta->set_summary(SummaryBits{summary | (std::uint64_t{1} << word.raw())});
        add_free_slots_(heap, facts, slab, 1);
    }
}

void HeapState::give_back_large_(SizeClass size_class, AddressWord const* first, core::ElementCount count) noexcept {
    std::uint32_t const units = large_run_units(size_class);
    auto const window_base = static_cast<std::uint64_t>(front_.window_base_);
    HeapId const self_id = heap_of(self()).expect("a heap that gives blocks back has the entry of a heap");
    for (std::size_t index = 0; index < count.raw(); ++index) {
        AddressWord const block = first[index];
        BadRelease const release{block, self(), size_class};
        std::uint64_t const offset = static_cast<std::uint64_t>(block) - window_base;
        if (offset >= front_.window_bytes_) [[unlikely]] {
            die_outside_window(release);
        }
        core::Option<OwnedChunk> owned = OwnedChunk::check(chunk_map(), block, front_.window_base_, self_id);
        if (owned.is_none()) [[unlikely]] {
            die_foreign_chunk(release, chunk_map().owner_of(block));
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
