// The bodies of the flush of a heap of the allocator of the base (the refill
// and the flush of foundation/alloc/HeapState.h): the flush of a full bin, the
// give-back of a run of blocks to their slabs with each check, the give-back
// of large runs to their chunks, and the flush of each bin of the testing
// door.  This file holds no variable.
//
// Give-back of a run
//   A flush gives back the older half of a bin in one walk of its blocks.  Three
//   forms of the walk give the same result, and the distances of the first
//   blocks choose the form (the choice of a walk).
//
//   Stretches  the form for blocks that follow each other in one slab, as a
//              program releases them in the order of its allocations.  The walk
//              opens the slab of a block and stays in it to the first block of
//              another slab.  In the slab it opens a word of the bitmap and
//              keeps it in a register while the blocks stay in that word.  A
//              stretch reads and writes the summary, the free count and the
//              place in a slab heap one time.  So a stretch writes each word of
//              the bitmap one time, and costs no chain through memory for each
//              block.
//   Spread     the form for blocks of one slab in a random order.  Almost each
//              block lies in another word than the block before it, so the walk
//              keeps the slab open and reads and writes the word of each block.
//              No branch depends on the word.
//   Steps      the form for blocks that lie in many slabs.  Each block opens its
//              slab and writes its records.  No branch depends on the slab, so a
//              random order of the slabs costs no mispredict.
//
// Checks of a block
//   The checks of the window, of the chunk and of the class run each time that a
//   walk opens a slab, and the other checks run for each block (the checks of a
//   release of foundation/alloc/HeapFront.h).  One multiply and one turn give
//   the quotient of the offset of the block from the first byte of a slab (the
//   slot of an offset of foundation/alloc/Metadata.h).  A quotient below the
//   slots of the slab is the slot of the block.  Each other block ends the slab:
//   a block of another slab, and an address inside a slot.  The checks of the
//   next slab decide what the block is.  So one compare finds the end of a slab
//   and a bad first byte.
//
//   A stretch counts the quotient from the first slot of the open word.  A
//   quotient below the slots of that word is the bit of the block.  Each other
//   block closes the word, and the quotient from the first byte of the slab then
//   tells whether the block opens another word or ends the slab.  So the loop of
//   the blocks of one word has one compare for the word, the slab and the first
//   byte.
//
//   One test of the bit finds a second release.  A second release of one block in
//   one run finds the bit that the first one set, in the open word or in the
//   bitmap.  Complexity: O(n) for n blocks, and the moves of the slab heaps.
//
// Choice of a walk
//   The median of the distances of three pairs of neighbours chooses the walk.
//   A run in order has at most one pair that crosses the end of a word or of a
//   slab, so its median is small.  A median of a slab or more chooses the steps,
//   and a median of a word or more the spread form.  A run of fewer than six
//   blocks takes the stretches.  A wrong choice costs time and changes no
//   result.

#include <foundation/alloc/HeapState.h>

#include <foundation/Platform.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/LargeBlocks.h>
#include <foundation/alloc/LargeSpace.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Records.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/SlabHeap.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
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

void HeapFront::flush_(SizeClass size_class, AddressWord word) noexcept {
    if (is_sentinel(*this)) {
        detail::release_with_a_claim_(size_class, word);
        return;
    }
    HeapState::behind(*this).flush_bin_(size_class, word);
}

void HeapState::flush_bin_(SizeClass size_class, AddressWord word) noexcept {
    // A child of a fork with no hook repairs before its first drain.
    run_slow_path_([this, size_class, word]() noexcept {
        count_slow_path_(size_class);
        // The envelopes of the inbox go to the lists of their classes, so the inbox
        // stays short for the next refill (the waiting envelopes).
        static_cast<void>(sort_linked_inbox_(core::none));
        HeapFront::Bin& bin = front_.bins_[size_class.row().raw()];
        auto* const full_begin = __builtin_bit_cast(AddressWord*, bin.full_begin);
        auto* const empty_end = __builtin_bit_cast(AddressWord*, bin.empty_end);
        auto const capacity = static_cast<std::size_t>(empty_end - full_begin);
        std::size_t const given = capacity / 2;
        std::size_t const kept = capacity - given;
        give_back_words_(size_class, empty_end - given, core::ElementCount{given});
        // The newer half moves up to end at empty_end.  The run moves up, so the
        // copy starts at its last word.
        for (std::size_t index = kept; index-- > 0;) {
            full_begin[given + index] = full_begin[index];
        }
        AddressWord* const head = full_begin + given - 1;
        *head = word;
        bin.head = __builtin_bit_cast(std::uint64_t, head);
    });
}

void HeapState::run_idle_turn_(core::Option<SizeClass> active) noexcept {
    using IdleWord = decltype(last_used_.bits());
    IdleClasses const used = core::mint_bit_set_from_bits<kIdleClassCount>(
                                 core::wrapping_narrow<IdleWord>(active_classes_.bits() >> (kFirstIdleClass - 1)))
                                 .expect("the shift leaves one bit for each class of the set");
    give_kept_large_();
    // At a tick, a bin whose last blocks came back with no flush goes home too.
    bool const is_tick = front_.ticks().word() % kHeapTickPeriod == 0;
    if (is_tick || !last_used_.is_subset_of(used)) give_idle_bins_(used);
    last_used_ = used;
    active_classes_.intersect(kClassesOfTicks);
    note_active_(active);
}

void HeapState::give_kept_large_() noexcept {
    auto const kept = __builtin_bit_cast(GranuleRun, front_.kept_large_());
    if (kept.is_empty()) return;
    front_.set_kept_large_(KeptLarge::none);
    process_large_blocks.give(kept);
}

void HeapState::give_idle_bins_(IdleClasses const& used) noexcept {
    for (core::Index<kIdleClassCount> const place : core::IndexRange<kIdleClassCount>{}) {
        HeapFront::Bin& bin = front_.bins_[kFirstIdleClass + place.raw()];
        if (bin.head == bin.empty_end || used.test(place)) continue;
        SizeClass const size_class = SizeClass::of_key(SizeClassKey::mask(kFirstIdleClass - 1 + place.raw()));
        give_back_words_(size_class, __builtin_bit_cast(AddressWord const*, bin.head), front_.bin_blocks(size_class));
        bin.head = bin.empty_end;
    }
}

void HeapState::shrink_idle_bins_() noexcept {
    for (core::Index<kFirstIdleClass - 1> const place : core::IndexRange<kFirstIdleClass - 1>{}) {
        SizeClassKey const key = SizeClassKey::mask(place.raw());
        if (active_classes_.test(key)) continue;
        SizeClass const size_class = SizeClass::of_key(key);
        HeapFront::Bin& bin = front_.bins_[size_class.row().raw()];
        auto* const top = __builtin_bit_cast(AddressWord*, bin.head);
        auto* const empty_end = __builtin_bit_cast(AddressWord*, bin.empty_end);
        std::size_t const count =
            core::narrow<std::size_t>(empty_end - top).expect("the top of a bin stack lies at or below its empty end");
        // Half of the blocks, rounded up.  So the last block of an idle bin goes back
        // too, and it does not hold its chunk for ever.
        std::size_t const given = count - count / 2;
        if (given == 0) continue;
        // The older half lies next to empty_end, and it goes back.  The newer
        // half moves up to end at empty_end.  The run moves up, so the copy
        // starts at its last word.
        give_back_words_(size_class, empty_end - given, core::ElementCount{given});
        std::size_t const kept = count - given;
        for (std::size_t index = kept; index-- > 0;) {
            top[given + index] = top[index];
        }
        bin.head = __builtin_bit_cast(std::uint64_t, top + given);
    }
}

namespace detail {

// The three walks of the give-back of a run (the give-back of a run).  Each walk
// is a function of its own, so test/shape/check_alloc_loops.py reads the loop of
// the stretches.  foundation/alloc/HeapState.h declares the door, and HeapState
// befriends it.
struct GiveBackDoor {
    // Gives the waiting envelopes and each block of each bin back (flush_bins and the end of a thread).  Each of the
    // two callers has this body in its own code, so a flush on cold caches reads the lines of one function.
    // Complexity: linear in the blocks of the bins and of the envelopes.
    [[gnu::always_inline]] static inline void empty_each_bin(HeapState& heap) noexcept {
        heap.give_back_all_waiting_();
        for (SizeClassKey const key : core::IndexRange<kSizeClassCount>{}) {
            SizeClass const size_class = SizeClass::of_key(key);
            HeapFront::Bin& bin = heap.front_.bins_[size_class.row().raw()];
            core::ElementCount const count = heap.front_.bin_blocks(size_class);
            if (count.raw() != 0)
                heap.give_back_words_(size_class, __builtin_bit_cast(AddressWord const*, bin.head), count);
            bin.head = bin.empty_end;
        }
    }

    // Gives the count blocks of the class from first back to their slabs of the
    // heap, through the walk that the first blocks choose (the choice of a walk).
    // The window starts at a whole count of chunks, so two addresses with the
    // same bits above the shift of a slab lie in one slab.  The shift of a word is
    // the largest power of two in the bytes of its slots.  Complexity: O(n) for n
    // blocks.
    [[gnu::always_inline]] static inline void
    give_back_run(HeapState& heap, SizeClass size_class, AddressWord const* first, core::ElementCount count) noexcept {
        std::uint32_t const slab_shift = slab_kind_of(size_class) == SlabKind::small ? kUnitShift : kChunkShift;
        std::uint64_t const word_bytes = std::uint64_t{64} * slot_facts_of(size_class).slot_bytes;
        int const word_shift = core::bit_width(word_bytes) - 1;
        std::uint64_t const distance = median_distance(first, count.raw());
        if ((distance >> slab_shift) != 0) {
            give_back_steps_(heap, size_class, first, count.raw());
        } else if ((distance >> word_shift) != 0) {
            give_back_spread_(heap, size_class, first, count.raw());
        } else {
            give_back_stretches_(heap, size_class, first, count.raw());
        }
    }

private:
    // The blocks of the three pairs at the start of a run that choose the walk.
    static constexpr std::size_t kLookedBlocks = 6;

    struct RunFacts;

    // The median of the distances of the first three pairs of neighbours, or zero
    // for a run of fewer blocks.  The distance of a pair is the word of the bits
    // in which its addresses differ.  Complexity: O(1).
    [[nodiscard, gnu::always_inline]] static inline std::uint64_t median_distance(AddressWord const* first,
                                                                                  std::size_t count) noexcept {
        if (count < kLookedBlocks) return 0;
        auto const distance_at = [first](std::size_t index) noexcept {
            return static_cast<std::uint64_t>(first[index]) ^ static_cast<std::uint64_t>(first[index + 1]);
        };
        std::uint64_t const one = distance_at(0);
        std::uint64_t const two = distance_at(2);
        std::uint64_t const three = distance_at(4);
        return core::max(core::min(one, two), core::min(core::max(one, two), three));
    }

    // The blocks of a run from begin up to next.
    [[nodiscard, gnu::always_inline]] static inline std::uint64_t count_between(AddressWord const* begin,
                                                                                AddressWord const* next) noexcept {
        return core::narrow<std::uint64_t>(next - begin).expect("a walk goes up through its run");
    }

    [[gnu::noinline]] static void give_back_stretches_(HeapState& heap, SizeClass size_class, AddressWord const* first,
                                                       std::size_t count) noexcept;
    [[gnu::noinline]] static void give_back_spread_(HeapState& heap, SizeClass size_class, AddressWord const* first,
                                                    std::size_t count) noexcept;
    [[gnu::noinline]] static void give_back_steps_(HeapState& heap, SizeClass size_class, AddressWord const* first,
                                                   std::size_t count) noexcept;

    // Counts GIVEN more free slots of the slab, and moves the slab to the slab
    // heap of its state.  Complexity: O(1), and O(log n) amortized for a move.
    [[gnu::always_inline]] static inline void add_free_slots_(HeapState& heap, RunFacts const& facts, SlabBuilt slab,
                                                              std::uint64_t given) noexcept;
};

}  // namespace detail

void HeapState::give_back_words_(SizeClass size_class, AddressWord const* first, core::ElementCount count) noexcept {
    if (is_large_class(size_class)) {
        give_back_large_(size_class, first, count);
    } else {
        detail::GiveBackDoor::give_back_run(*this, size_class, first, count);
    }
}

void HeapState::flush_bins() noexcept {
    if (is_sentinel(*this)) return;
    give_kept_large_();
    pass_gate_([this]() noexcept {
        // The blocks of the bins free pages, so the purger starts the steps of the rest again (the visits).
        look_epoch_.store_release(alloc_root_.told_epoch(claimed_()));
        detail::GiveBackDoor::empty_each_bin(*this);
    });
}

void HeapState::empty_bins_() noexcept { detail::GiveBackDoor::empty_each_bin(*this); }

// The facts of a run that the loops of a walk keep in registers: the facts of
// the class and copies of the facts of the heap.
struct detail::GiveBackDoor::RunFacts final {
    SizeClass size_class;
    SlotFacts slots;
    // A medium slab is the whole chunk: the record of its unit 0.
    bool is_small;
    std::uint64_t window_base;
    std::uint64_t window_bytes;
    SlabView slab_records;
    ChunkView chunk_records;
    BiasedChunkMap chunk_map;
    ChunkOwner self;
    HeapId self_id;

    // The facts of a run of blocks of the class of the heap.  The sentinel gives
    // no block back, so the heap has an id and its views read records.  The three
    // invariants hold for each run.  They stand here one time, so the compiler
    // knows them in the loop of a walk and tests none of them for each block.
    [[nodiscard, gnu::always_inline]] static inline RunFacts of(HeapState const& heap, SizeClass size_class) noexcept {
        SlotFacts const slots = slot_facts_of(size_class);
        CRUCIBLE_FATAL_INVARIANT(slots.slab_slots <= kSlabBitmapWords * 64);
        CRUCIBLE_FATAL_INVARIANT(!heap.slab_records_.is_empty());
        CRUCIBLE_FATAL_INVARIANT(!heap.chunk_records_.is_empty());
        return RunFacts{
            .size_class = size_class,
            .slots = slots,
            .is_small = slab_kind_of(size_class) == SlabKind::small,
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

    // The quotient of the offset of a block from the first byte of a slot: the
    // count of the slots between the two, or a very large number for a block that
    // is no first byte of a slot at or after it (the slot of an offset of
    // foundation/alloc/Metadata.h).
    [[nodiscard, gnu::always_inline]] inline std::uint64_t quotient_of(AddressWord block,
                                                                       std::uint64_t slot_address) const noexcept {
        return slot_quotient(slots, core::ByteCount{static_cast<std::uint64_t>(block) - slot_address});
    }

    // The slot of a block in its slab.  A block that is not the first byte of a
    // slot of the slab ends the process.  A slab has at most 4096 slots, so the
    // word of a slot is below kSlabBitmapWords, and mask() of it gives the word
    // itself.
    [[nodiscard, gnu::always_inline]] inline std::uint64_t slot_at(AddressWord block,
                                                                   std::uint64_t slab_address) const noexcept {
        std::uint64_t const quotient = quotient_of(block, slab_address);
        if (quotient >= slots.slab_slots) [[unlikely]] {
            die_inside_slot(BadRelease{block, self, size_class});
        }
        return quotient;
    }

    // The word of a bitmap after the slot is free.  A slot that is free already
    // ends the process.
    [[nodiscard, gnu::always_inline]] inline std::uint64_t with_free_slot(std::uint64_t bits, AddressWord block,
                                                                          std::uint64_t slot) const noexcept {
        std::uint64_t const bit = std::uint64_t{1} << (slot & 63);
        if ((bits & bit) != 0) [[unlikely]] {
            die_second_release(BadRelease{block, self, size_class});
        }
        return bits | bit;
    }
};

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
    facts.chunk_records.at(ChunkVoucher::chunk_of(slab))->note_free_frames();
    // A full slab is in no slab heap: the take of its last free slot was an
    // earlier call, so the record mint proves it detached here.  That take left the
    // page marks as they were, and each page of the slab held a block after it, so
    // the marks go here (the page sets of foundation/alloc/Metadata.h).
    SlabHeap& partial = heap.partial_.heaps[facts.size_class.row().raw()];
    if (free_after == slab_slots) [[unlikely]] {
        if (free_before == 0) meta->forget_page_marks();
        DetachedSlab detached =
            free_before != 0 ? partial.remove(records, slab) : SlabHeap::prove_detached(records, slab);
        heap.file_empty_slab_(std::move(detached), facts.is_small ? SlabKind::small : SlabKind::medium);
    } else if (free_before == 0) [[unlikely]] {
        meta->forget_page_marks();
        partial.insert(records, SlabHeap::prove_detached(records, slab));
    }
}

void detail::GiveBackDoor::give_back_stretches_(HeapState& heap, SizeClass size_class, AddressWord const* first,
                                                std::size_t count) noexcept {
    RunFacts const facts = RunFacts::of(heap, size_class);
    std::uint64_t const slab_slots = facts.slots.slab_slots;
    AddressWord const* next = first;
    AddressWord const* const end = first + count;
    while (next != end) {
        SlabBuilt const slab = facts.slab_of(*next);
        auto const meta = facts.slab_records.at(slab);
        std::uint64_t const slab_address = facts.first_byte_of(slab);
        auto summary = static_cast<std::uint64_t>(meta->summary());
        AddressWord const* const begin = next;
        std::uint64_t slot = facts.slot_at(*next, slab_address);
        // Each turn opens one word of the bitmap of the slab.
        do {
            BitmapWordIndex const open = BitmapWordIndex::mask(slot >> 6);
            std::uint64_t const word_first = slot & ~std::uint64_t{63};
            std::uint64_t const word_address = slab_address + word_first * facts.slots.slot_bytes;
            // The last word of a slab can hold fewer than 64 slots.
            std::uint64_t const word_slots = core::min(slab_slots - word_first, std::uint64_t{64});
            auto bits = static_cast<std::uint64_t>(meta->bitmap_word(open));
            std::uint64_t place = slot - word_first;
            do {
                bits = facts.with_free_slot(bits, *next, place);
                ++next;
                if (next == end) break;
                place = facts.quotient_of(*next, word_address);
            } while (place < word_slots);
            // The word holds a bit that the turn set, so its summary bit is one.
            meta->set_bitmap_word(open, SlotBits{bits});
            summary |= std::uint64_t{1} << open.raw();
            if (next == end) break;
            slot = facts.quotient_of(*next, slab_address);
        } while (slot < slab_slots);
        meta->set_summary(SummaryBits{summary});
        add_free_slots_(heap, facts, slab, count_between(begin, next));
    }
}

void detail::GiveBackDoor::give_back_spread_(HeapState& heap, SizeClass size_class, AddressWord const* first,
                                             std::size_t count) noexcept {
    RunFacts const facts = RunFacts::of(heap, size_class);
    AddressWord const* next = first;
    AddressWord const* const end = first + count;
    while (next != end) {
        SlabBuilt const slab = facts.slab_of(*next);
        auto const meta = facts.slab_records.at(slab);
        std::uint64_t const slab_address = facts.first_byte_of(slab);
        auto summary = static_cast<std::uint64_t>(meta->summary());
        AddressWord const* const begin = next;
        std::uint64_t slot = facts.slot_at(*next, slab_address);
        do {
            BitmapWordIndex const word = BitmapWordIndex::mask(slot >> 6);
            auto const bits = static_cast<std::uint64_t>(meta->bitmap_word(word));
            meta->set_bitmap_word(word, SlotBits{facts.with_free_slot(bits, *next, slot)});
            summary |= std::uint64_t{1} << word.raw();
            ++next;
            if (next == end) break;
            slot = facts.quotient_of(*next, slab_address);
        } while (slot < facts.slots.slab_slots);
        meta->set_summary(SummaryBits{summary});
        add_free_slots_(heap, facts, slab, count_between(begin, next));
    }
}

void detail::GiveBackDoor::give_back_steps_(HeapState& heap, SizeClass size_class, AddressWord const* first,
                                            std::size_t count) noexcept {
    RunFacts const facts = RunFacts::of(heap, size_class);
    for (std::size_t index = 0; index < count; ++index) {
        AddressWord const block = first[index];
        SlabBuilt const slab = facts.slab_of(block);
        auto const meta = facts.slab_records.at(slab);
        std::uint64_t const slot = facts.slot_at(block, facts.first_byte_of(slab));
        BitmapWordIndex const word = BitmapWordIndex::mask(slot >> 6);
        auto const bits = static_cast<std::uint64_t>(meta->bitmap_word(word));
        meta->set_bitmap_word(word, SlotBits{facts.with_free_slot(bits, block, slot)});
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
        record->note_free_frames();
        file_large_chunk_(ChunkVoucher::slab_of(chunk_records_, chunk_built, kFirstUnit)
                              .expect("a chunk of large runs has the record of each unit built"),
                          before, after);
    }
}

}  // namespace foundation::alloc
