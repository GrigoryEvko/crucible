// The cold bodies of the refill of a heap of the allocator of the base (the
// refill and the flush of foundation/alloc/HeapState.h): the refill of an empty bin,
// the start of a slab, the take of a large run, the give-back of the empty
// chunks, and the census of the testing door.  The take and the give-back of
// a chunk are doors of the window in src/foundation/alloc/Root.cpp.  This
// file holds no variable: each word is a field of a HeapState or of a record
// of the metadata region.
//
// The empty chunks go back at a tick with a surplus of them, at the end of a thread
// and at the claim of an orphan (the empty chunks of foundation/alloc/HeapState.h).
// Two kinds of memory stay resident:
//   - The blocks in the bins of a thread that sleeps, because it runs no tick.  The
//     purger gives its free pages back (the visits of foundation/alloc/HeapState.h).
//   - The blocks that other threads freed into an orphan, until a claim
//     adopts it.  The purge drains no orphan.
//
// The words of an envelope of the class of a refill go into the bin with no
// read of a bitmap (the waiting envelopes of foundation/alloc/HeapState.h).  So
// the refill finds no second release of such a word.  The flush of the bin
// finds it when both words are in the bin, or when the slot of the word is
// free.
//
// A build with ASan or TSan gives the words home before the refill takes
// blocks, and finds the second release there.  So such a build does not run the
// direct way.  Two tests of test/foundation/test_alloc_remote.cpp hold it in
// the builds with no ASan and no TSan, such as release-v3 and ubsan-strict:
//   - envelope_fills_the_bin_with_no_bitmap_work
//   - waiting_envelopes_fill_the_bin_one_at_a_time
// The sort takes each envelope out of the inbox with the same code in each
// build, and the direct way reads only words that the heap owns after it.  So
// TSan sees each access that two threads share.
//
// Neither build finds a second release whose envelope comes after the heap gave
// the block out again.  It looks like the release of the new owner.

#include <foundation/alloc/HeapState.h>

#include <foundation/Platform.h>
#include <foundation/alloc/AmbientBlock.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Records.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/SlabHeap.h>
#include <foundation/alloc/TakeRefusal.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/NonZeroCount.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Report.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::alloc {

namespace {

// The first byte of a slab: the index of its record times the bytes of a
// unit, after the base of the window (the records of
// foundation/alloc/Metadata.h).  A medium slab holds the unit 0 of its chunk,
// so the same product gives the first byte of its chunk.
[[nodiscard]] std::uint64_t slab_first_byte(AddressWord window_base, SlabBuilt slab) noexcept {
    return static_cast<std::uint64_t>(window_base) + (std::uint64_t{slab.index().raw()} << kUnitShift);
}

// The unit 0 of a chunk.
constexpr UnitIndex kFirstUnit{core::StaticIndex<0>{}};

// The most chunks of one push of the surplus of a heap (the empty chunks of
// foundation/alloc/HeapState.h).
constexpr std::size_t kSurplusBatch = 64;

// Writes the bitmap of a slab of the class with each slot free: the first
// slab_slots(class) bits set, and the summary bit of each word that holds
// one.  A slab that held another class can hold more set bits, so the call
// writes each word of the slots of its kind.  The page sets keep their value,
// because the start of a class changes no frame (the page sets of
// foundation/alloc/Metadata.h).  Complexity: slot_words_of(class) words.
void start_bitmap(SlabMeta& meta, SizeClass size_class) noexcept {
    std::uint32_t const slots = detail::slot_facts_of(size_class).slab_slots;
    std::size_t const words = slot_words_of(size_class);
    std::uint64_t summary = 0;
    for (std::size_t raw = 0; raw < words; ++raw) {
        BitmapWordIndex const word = BitmapWordIndex::mask(raw);
        auto const first = static_cast<std::uint32_t>(word.raw() * 64);
        std::uint64_t bits = 0;
        if (first + 64 <= slots) {
            bits = ~std::uint64_t{0};
        } else if (first < slots) {
            bits = (std::uint64_t{1} << (slots - first)) - 1;
        }
        meta.set_bitmap_word(word, SlotBits{bits});
        if (bits != 0) summary |= std::uint64_t{1} << word.raw();
    }
    meta.set_size_class(size_class);
    meta.set_free_count(
        SlabSlotCount{core::narrow<std::uint16_t>(slots).expect("the slots of a slab fit the free count")});
    meta.set_summary(SummaryBits{summary});
}

// The bytes of a base page, and of a cache line.
constexpr std::size_t kPageBytes = std::size_t{1} << kPageShift;
constexpr std::size_t kLineBytes = 64;

// The slot that the first refill from a slab with each slot free gives out
// first, at the number of each class with a slab (the first slot of
// foundation/alloc/HeapState.h).
struct FirstSlots final {
    std::uint8_t slots[kLastMediumClass + 1]{};
};

// Each class takes the lowest slot of its first refill that starts in a line
// of the page that no class before it took.  The class of 16 bytes comes
// first, because its refill covers only 16 lines.  The others follow from the
// largest one down, because a large slot has the fewest places in a page.
// Complexity: the classes times the slots of a refill, at compile time.
[[nodiscard]] consteval FirstSlots build_first_slots() noexcept {
    FirstSlots result{};
    // The line 0 is the line of each class whose slot is a count of pages.
    std::uint64_t taken_lines = 1;
    auto const take_line = [&result, &taken_lines](std::uint32_t value) noexcept {
        SizeClass const size_class =
            SizeClass::check(core::narrow<std::uint8_t>(value).expect("a class fits a byte")).expect("a class");
        std::size_t const bytes = slot_bytes(size_class).raw();
        for (std::uint32_t slot = 0; slot < bin_capacity(size_class) / 2; ++slot) {
            std::uint64_t const line = std::uint64_t{1} << (slot * bytes % kPageBytes / kLineBytes);
            if ((taken_lines & line) != 0) continue;
            taken_lines |= line;
            result.slots[value] = core::narrow<std::uint8_t>(slot).expect("a refill takes at most 64 slots");
            return;
        }
    };
    take_line(1);
    for (std::uint32_t value = kLastMediumClass; value > 1; --value)
        take_line(value);
    return result;
}
constexpr FirstSlots kFirstSlots = build_first_slots();

// True when the bitmap of a slab agrees with its free count and its summary
// word, and holds no set bit past the slots of its class (the census).  The
// words after the slots of a medium slab hold its page sets, so no bit of the
// summary names one.  Complexity: kSlabBitmapWords words.
[[nodiscard]] bool is_bitmap_sound(SlabMeta const& meta) noexcept {
    std::uint32_t const slots = detail::slot_facts_of(meta.size_class()).slab_slots;
    // A unit with no class has no slot, and each word of its bitmap is zero.
    std::size_t slot_words = kSlabBitmapWords;
    for (SizeClass const size_class : meta.size_class())
        slot_words = slot_words_of(size_class);
    auto const summary = static_cast<std::uint64_t>(meta.summary());
    std::size_t free = 0;
    bool is_sound = slot_words == kSlabBitmapWords || (summary >> slot_words) == 0;
    for (std::size_t raw = 0; raw < slot_words; ++raw) {
        BitmapWordIndex const word = BitmapWordIndex::mask(raw);
        auto const bits = static_cast<std::uint64_t>(meta.bitmap_word(word));
        auto const first = static_cast<std::uint32_t>(word.raw() * 64);
        std::uint64_t allowed = 0;
        if (first + 64 <= slots) {
            allowed = ~std::uint64_t{0};
        } else if (first < slots) {
            allowed = (std::uint64_t{1} << (slots - first)) - 1;
        }
        bool const has_summary_bit = ((summary >> word.raw()) & 1U) != 0;
        is_sound = is_sound && (bits & ~allowed) == 0 && has_summary_bit == (bits != 0);
        free += static_cast<std::size_t>(core::popcount(bits));
    }
    return is_sound && free == meta.free_count().raw();
}

// Puts the slab into the list of the wanted slabs with the highest indexes, which
// the list keeps in the order of the indexes.  A full list gives up its lowest slab
// for a higher one.  wanted is at most kSurplusBatch.  Complexity: O(wanted).
void offer_highest(core::FixedList<SlabBuilt, kSurplusBatch>& highest, std::size_t wanted, SlabBuilt slab) noexcept {
    using Rank = core::Index<kSurplusBatch>;
    auto const slab_at = [&highest](std::size_t rank) noexcept {
        return *highest.get(rank).expect("a rank below the size holds a slab");
    };
    if (highest.size() == wanted) {
        if (slab < slab_at(0)) return;
        static_cast<void>(highest.remove(Rank{core::StaticIndex<0>{}}));
    }
    std::size_t rank = highest.size();
    while (rank > 0 && slab < slab_at(rank - 1))
        --rank;
    highest.insert(Rank::check(rank).expect("a list with a free place has a rank for the slab"), slab)
        .expect("the test above left a free place");
}

// The live runs of a chunk of large runs, and the fact of its unit map that
// the census checks: the live runs lie in the chunk, cover each unit that the
// map does not hold free, and cover no unit twice (the census).
struct RunCover final {
    std::size_t runs = 0;
    bool is_sound = true;
};

// The live runs of a chunk of large runs, by the class at the first unit of
// each run.  A chunk of large runs has the record of each unit built, so a
// unit with no record makes the cover not sound.  Complexity: kUnitsPerChunk
// records.
[[nodiscard]] RunCover cover_of(ChunkView chunks, SlabView records, ChunkBuilt chunk, UnitMap map) noexcept {
    RunCover cover{};
    std::uint32_t covered = 0;
    for (UnitIndex const unit : core::IndexRange<kUnitsPerChunk>{}) {
        core::Option<SlabBuilt> built = ChunkVoucher::slab_of(chunks, chunk, unit);
        if (built.is_none()) {
            cover.is_sound = false;
            continue;
        }
        // A unit with no class holds no live run, so the loop of its class
        // runs no time.
        for (SizeClass const size_class :
             records.at(std::move(built).expect("the test above found the record"))->size_class()) {
            if (!is_large_class(size_class)) {
                cover.is_sound = false;
                continue;
            }
            std::uint32_t const units = large_run_units(size_class);
            if (units > kUnitsPerChunk - unit.raw()) {
                cover.is_sound = false;
                continue;
            }
            std::uint32_t const bits = run_bits(unit, units);
            if ((covered & bits) != 0) cover.is_sound = false;
            covered |= bits;
            ++cover.runs;
        }
    }
    auto const free = static_cast<std::uint32_t>(map);
    if ((covered & free) != 0 || (covered | free) != ~std::uint32_t{0}) cover.is_sound = false;
    return cover;
}

}  // namespace

namespace detail {

// The cold bodies of the refill that a refusal can end (the refused takes of
// foundation/alloc/TakeRefusal.h).  Each one asks for its chunk before it
// changes a word of the heap, so a refusal leaves the heap as it was.
struct RefillDoor {
    // One block of the class from the heap of the calling thread: from its
    // bin, or through a refill.  front is the front of the calling thread.
    [[nodiscard]] static core::Result<AddressWord, TakeRefusal> take(HeapFront& front, SizeClass size_class) noexcept {
        if (is_sentinel(front)) {
            CRUCIBLE_TRY(claimed, try_claim_calling_heap_());
            static_cast<void>(claimed);
            return take(current_front(), size_class);
        }
        HeapState& heap = HeapState::behind(front);
        HeapFront::Bin const& bin = front.bins_[size_class.row().raw()];
        if (bin.head < bin.empty_end) return front.allocate(size_class);
        core::Option<TakeRefusal> refused = core::none;
        AddressWord const block = refill(heap, size_class, [&refused](TakeRefusal refusal) noexcept {
            refused = core::some(refusal);
            return AddressWord{0};
        });
        if (refused.is_some()) return core::err(std::move(refused).expect("the test above found the refusal"));
        return block;
    }

    // The block of the cold body of an empty bin, in a heap or in the
    // sentinel, whose thread claims its heap first.  A refusal gives the
    // result of refused, which is the end of the process or the address 0.
    template <class Refused>
    [[nodiscard, gnu::always_inline]] static AddressWord take_or(HeapFront& front, SizeClass size_class,
                                                                 Refused const& refused) noexcept {
        if (is_sentinel(front)) [[unlikely]] {
            return take(front, size_class).match([](AddressWord block) noexcept { return block; }, refused);
        }
        return refill(HeapState::behind(front), size_class, refused);
    }

    // The refill of the empty bin of the class of a claimed heap: half a bin
    // of blocks, or fewer when a chunk is refused after the first block.  It
    // gives the first block, and the bin holds the others.  A turn with a
    // partial slab takes the slots with no refusal to look at.  Only the turn
    // that starts a slab or takes a large run can meet one, and refused gives
    // the result when the bin is still empty.  Each caller has its own copy of
    // this body, so a refill makes no call more than its takes of slots.
    template <class Refused>
    [[nodiscard, gnu::always_inline]] static AddressWord refill(HeapState& heap, SizeClass size_class,
                                                                Refused const& refused) noexcept {
        AddressWord block{};
        ClaimedHeap const claimed = heap.claimed_();
        // A child of a fork with no hook repairs before its first drain.
        heap.run_slow_path_([&heap, &claimed, &size_class, &refused, &block]() noexcept {
            block = refill_in_gate(heap, claimed, size_class, refused);
        });
        return block;
    }

    // The body of a refill, inside of the gate of the heap (the visits of foundation/alloc/HeapState.h).
    template <class Refused>
    [[nodiscard, gnu::always_inline]] static AddressWord
    refill_in_gate(HeapState& heap, ClaimedHeap const& claimed, SizeClass size_class, Refused const& refused) noexcept {
        heap.count_slow_path_(size_class);
        HeapFront::Bin& bin = heap.front_.bins_[size_class.row().raw()];
        // A bin holds at least two addresses, so the half is at least one.
        auto* const empty_end = __builtin_bit_cast(AddressWord*, bin.empty_end);
        auto* const full_begin = __builtin_bit_cast(AddressWord*, bin.full_begin);
        // The waiting envelopes of the class come first: their words fill the
        // empty bin with no bitmap work (the waiting envelopes).
        std::size_t const from_envelopes = heap.take_from_envelopes_(size_class).raw();
        if (from_envelopes != 0) {
            AddressWord* const top = empty_end - from_envelopes;
            bin.head = head_after(top);
            ++heap.front_.envelope_refills_;
            return *top;
        }
        auto const wanted = static_cast<std::size_t>(empty_end - full_begin) / 2;
        AddressWord* const first = empty_end - wanted;
        AddressWord* top = first;
        std::size_t filled = 0;
        // A class of the large runs has no slab with slots, so each turn of it
        // is a start.
        bool const has_slots = !is_large_class(size_class);
        // The check of the rest is the one test of the loop, and its proof
        // goes to the take of the blocks.
        while (true) {
            core::Option<core::NonZeroCount> rest = core::NonZeroCount::check(core::ElementCount{wanted - filled});
            if (rest.is_none()) break;
            core::NonZeroCount const wanted_now = std::move(rest).expect("the rest is not zero");
            SlabLink const lowest = has_slots ? heap.partial_.heaps[size_class.row().raw()].min() : SlabLink{};
            if (!lowest.is_none()) [[likely]] {
                SlabBuilt const slab = lowest.built().expect("a partial heap that is not empty names a built slab");
                filled += heap.take_slots_(size_class, slab, first + filled, wanted_now).raw();
                continue;
            }
            core::Result<core::ElementCount, TakeRefusal> started =
                start_blocks(heap, claimed, size_class, first + filled, wanted_now);
            if (started.is_err()) [[unlikely]] {
                if (filled == 0) return refused(std::move(started).err().expect("the test above found a refusal"));
                top = move_up(first, filled, empty_end);
                break;
            }
            filled += std::move(started).expect("the test above found blocks").raw();
        }
        bin.head = head_after(top);
        return *top;
    }

    // Removes the pages of the taken blocks at first from both page sets of the slab
    // (the page sets of foundation/alloc/Metadata.h).  The slots of a take come in the
    // order of their addresses, and each slot between the first and the last one was
    // taken before or comes from this take.  So each page between them holds a taken
    // block.  It reads the class and the base of the slab again, and its caller is out of
    // line, so the loop of HeapState::take_slots_ keeps no value for it.
    [[gnu::always_inline]] static void touch_taken_pages(HeapState& heap, SlabBuilt slab, AddressWord const* first,
                                                         std::size_t taken) noexcept {
        auto const record = heap.slab_records_.at(slab);
        SizeClass const size_class = record->size_class().expect("a slab with a taken block has a class");
        std::uint64_t const base = slab_first_byte(heap.front_.window_base_, slab);
        std::uint64_t const first_byte = static_cast<std::uint64_t>(first[0]) - base;
        std::uint64_t const last_byte =
            static_cast<std::uint64_t>(first[taken - 1]) - base + slot_facts_of(size_class).slot_bytes - 1;
        record->touch_pages(slab_kind_of(size_class), ChunkPageIndex::mask(first_byte >> kPageShift),
                            ChunkPageIndex::mask(last_byte >> kPageShift));
    }

    // The end of a take that leaves a free slot in a slab with a mark (HeapState::take_slots_).  The taken pages
    // leave the open boxes and the page sets.  An answer of the purger can come later, because its read goes
    // by the aged set (the late answer of foundation/alloc/RunBox.h).
    [[gnu::noinline]] static void end_marked_take(HeapState& heap, SlabBuilt slab, AddressWord const* first,
                                                  std::size_t taken) noexcept {
        if (heap.slab_records_.at(slab)->box_marks() != BoxMarks{}) [[unlikely]]
            leave_boxes(heap, slab, first, taken);
        touch_taken_pages(heap, slab, first, taken);
    }

    // The pages from the first block to the last one leave the boxes, and the slab gets its exact bits.  A
    // page of a box can be in no page set, because the start of a slab leaves the pages of its units in the
    // boxes.  It reads the class of the slab again, as touch_taken_pages does.  Complexity: as
    // HeapState::settle_boxes_.
    [[gnu::cold, gnu::noinline]] static void leave_open_boxes(HeapState& heap, SlabBuilt slab, AddressWord const* first,
                                                              std::size_t taken) noexcept {
        auto const record = heap.slab_records_.at(slab);
        SizeClass const size_class = record->size_class().expect("a slab with a taken block has a class");
        auto const window = static_cast<std::uint64_t>(heap.front_.window_base_);
        std::uint64_t const first_byte = static_cast<std::uint64_t>(first[0]) - window;
        std::uint64_t const last_byte =
            static_cast<std::uint64_t>(first[taken - 1]) - window + slot_facts_of(size_class).slot_bytes - 1;
        ChunkIndex const chunk{core::wrapping_narrow<std::uint32_t>(first_byte >> kChunkShift)};
        PageSpan const taken_pages{.chunk = chunk,
                                   .first = ChunkPageIndex::mask(first_byte >> kPageShift),
                                   .last = ChunkPageIndex::mask(last_byte >> kPageShift)};
        PageSpan const pages_of_slab = slab_kind_of(size_class) == SlabKind::small
                                         ? whole_unit(chunk, UnitIndex::mask(slab.index().raw()))
                                         : whole_chunk(chunk);
        record->set_box_marks(heap.settle_boxes_(taken_pages, pages_of_slab));
    }

    // The take from a slab with the mark of a box.  When no such box is open, the marks are old and they go.
    // Complexity: O(1), or as leave_open_boxes.
    [[gnu::noinline]] static void leave_boxes(HeapState& heap, SlabBuilt slab, AddressWord const* first,
                                              std::size_t taken) noexcept {
        auto const record = heap.slab_records_.at(slab);
        if (heap.needs_settled_boxes_(record->box_marks())) [[unlikely]]
            return leave_open_boxes(heap, slab, first, taken);
        record->set_box_marks(BoxMarks{});
    }

    // Takes a slab with no free slot out of the partial slabs of its class.
    [[gnu::always_inline]] static void detach_full_slab(HeapState& heap, SizeClass size_class,
                                                        SlabBuilt slab) noexcept {
        heap.partial_.heaps[size_class.row().raw()]
            .remove(heap.slab_records_, slab)
            .end("a full slab is in no slab heap until a give-back frees a slot");
    }

    // The end of the take of a large run from a chunk with the bit of a box.  The units that the take removed
    // from the map before leave the open boxes, and the chunk gets its exact bits (the box marks of
    // foundation/alloc/Metadata.h).  Complexity: O(1), or as HeapState::settle_boxes_.
    [[nodiscard, gnu::cold, gnu::noinline]] static AddressWord
    end_run_beside_box(HeapState& heap, SlabBuilt first_unit, SlabBuilt run, UnitMap before, UnitMap after) noexcept {
        std::uint32_t const taken = static_cast<std::uint32_t>(before) & ~static_cast<std::uint32_t>(after);
        std::size_t const first_page = UnitIndex::mask(run.index().raw()).raw() * kPagesPerUnit;
        std::size_t const pages = core::wrapping_narrow<std::uint32_t>(core::popcount(taken)) * kPagesPerUnit;
        ChunkIndex const chunk{run.index().raw() / kUnitsPerChunk};
        PageSpan const taken_pages{.chunk = chunk,
                                   .first = ChunkPageIndex::mask(first_page),
                                   .last = ChunkPageIndex::mask(first_page + pages - 1)};
        auto const record = heap.chunk_records_.at(ChunkVoucher::chunk_of(run));
        record->set_box_marks(heap.needs_settled_boxes_(record->box_marks())
                                  ? heap.settle_boxes_(taken_pages, whole_chunk(chunk))
                                  : BoxMarks{});
        heap.file_large_chunk_(first_unit, before, after);
        return AddressWord{slab_first_byte(heap.front_.window_base_, run)};
    }

private:
    // The stack of a bin ends at its last word, so the blocks of a short
    // refill move up to it, the last one first.  The result is the new first
    // word.  Complexity: O(filled).
    [[nodiscard, gnu::cold, gnu::noinline]] static AddressWord* move_up(AddressWord const* first, std::size_t filled,
                                                                        AddressWord* empty_end) noexcept {
        AddressWord* const top = empty_end - filled;
        for (std::size_t index = filled; index-- > 0;)
            top[index] = first[index];
        return top;
    }

    // The head of a bin whose first word at top goes to the caller.
    [[nodiscard, gnu::always_inline]] static std::uint64_t head_after(AddressWord const* top) noexcept {
        return __builtin_bit_cast(std::uint64_t, top + 1);
    }

    // At least one block of the class into the words from first, and at most
    // wanted, for a class with no partial slab: one run of a class of the
    // large runs, or the slots of a slab that starts here.  Each refusal of a
    // refill comes from this function.
    [[nodiscard, gnu::cold, gnu::noinline]] static core::Result<core::ElementCount, TakeRefusal>
    start_blocks(HeapState& heap, ClaimedHeap const& claimed, SizeClass size_class, AddressWord* first,
                 core::NonZeroCount wanted) noexcept {
        if (is_large_class(size_class)) {
            CRUCIBLE_TRY(run, take_run(heap, claimed, size_class));
            *first = run;
            return core::ElementCount{std::size_t{1}};
        }
        CRUCIBLE_TRY(slab, start_slab(heap, claimed, size_class));
        core::ElementCount const taken = heap.take_slots_(size_class, slab, first, wanted);
        // The slab gave its slots 0 to taken - 1 in this order.  The words get
        // the same slots from the first slot of the class on, and the slots
        // before it come last.
        std::size_t next = kFirstSlots.slots[size_class.row().raw()];
        if (next != 0 && next < taken.raw()) {
            std::uint64_t const base = slab_first_byte(heap.front_.window_base_, slab);
            std::uint64_t const bytes = slot_facts_of(size_class).slot_bytes;
            for (std::size_t index = 0; index < taken.raw(); ++index) {
                first[index] = AddressWord{base + next * bytes};
                next = next + 1 == taken.raw() ? 0 : next + 1;
            }
        }
        return taken;
    }

    // The free units of the chunk of large runs whose unit 0 the link names.
    [[nodiscard]] static UnitMap free_units_at(HeapState const& heap, SlabLink first_unit) noexcept {
        SlabBuilt const built =
            first_unit.built().expect("a slab heap of the large runs names the unit 0 of a built chunk");
        return heap.chunk_records_.at(ChunkVoucher::chunk_of(built))->free_units();
    }

    // One run of a class of the large runs: the lowest aligned run of its
    // units in the lowest chunk of the slab heaps that holds one, or in a
    // fresh chunk (the large runs).
    [[nodiscard]] static core::Result<AddressWord, TakeRefusal> take_run(HeapState& heap, ClaimedHeap const& claimed,
                                                                         SizeClass size_class) noexcept {
        std::uint32_t const units = large_run_units(size_class);
        // The lowest of the first chunks of the slab heaps of the run and of
        // each longer one.  A link keeps the order of the addresses, so the
        // lowest link is the lowest chunk.  A free run that is shorter than
        // the run and its step can start at a unit that is no whole count of
        // the step, so the map of the chunk decides.  A chunk of the last slab
        // heap has each unit free, as a fresh one, so its run starts at its
        // first unit with no search.
        SlabLink lowest = heap.large_chunks_.heaps[kUnitsPerChunk - 1].min();
        UnitIndex start = kFirstUnit;
        constexpr std::uint32_t kShorterLengths = ~std::uint32_t{0} >> 1;
        std::uint32_t lengths = heap.free_lengths_ & kShorterLengths & ~std::uint32_t{0} << (units - 1);
        for (; lengths != 0; lengths &= lengths - 1) {
            SlabLink const candidate = heap.large_chunks_.heaps[core::countr_zero(lengths)].min();
            if (!lowest.is_none() && !(candidate < lowest)) continue;
            for (UnitIndex const found : first_aligned_run(free_units_at(heap, candidate), units)) {
                lowest = candidate;
                start = found;
            }
        }
        CRUCIBLE_TRY(first_unit, lowest.is_none()
                                     ? start_large_chunk(heap, claimed)
                                     : core::Result<SlabBuilt, TakeRefusal>{lowest.built().expect(
                                           "a slab heap of the large runs names the unit 0 of a built chunk")});
        // The record of a unit of a chunk is built, so the record of the
        // chunk is built too (the voucher of foundation/alloc/Metadata.h).
        ChunkBuilt const chunk_built = ChunkVoucher::chunk_of(first_unit);
        auto const chunk = heap.chunk_records_.at(chunk_built);
        SlabBuilt const run = ChunkVoucher::slab_of(heap.chunk_records_, chunk_built, start)
                                  .expect("a chunk of large runs has the record of each unit built");
        std::uint32_t const bits = run_bits(start, units);
        UnitMap const before = chunk->free_units();
        // The map is metadata in memory, so the check runs here.
        CRUCIBLE_FATAL_INVARIANT((bits & ~static_cast<std::uint32_t>(before)) == 0);
        UnitMap const after{static_cast<std::uint32_t>(before) & ~bits};
        chunk->set_free_units(after);
        static_cast<void>(chunk->take_units(bits));
        heap.slab_records_.at(run)->set_size_class(size_class);
        // The test comes before the call, so no register keeps the record of the chunk over it.  The other path
        // ends the take itself, so no register keeps the words of the call over that path either.
        if (chunk->box_marks() != BoxMarks{}) [[unlikely]]
            return end_run_beside_box(heap, first_unit, run, before, after);
        heap.file_large_chunk_(first_unit, before, after);
        return AddressWord{slab_first_byte(heap.front_.window_base_, run)};
    }

    // A fresh chunk of large runs with each unit free, in the slab heap of
    // the runs of 32 units, as the record of its unit 0.
    [[nodiscard]] static core::Result<SlabBuilt, TakeRefusal> start_large_chunk(HeapState& heap,
                                                                                ClaimedHeap const& claimed) noexcept {
        CRUCIBLE_TRY(chunk, claim_window_chunk_(claimed));
        ++heap.front_.owned_chunks_;
        // Each unit is free until the take of the run, which counts the chunk out
        // again (file_large_chunk_).
        ++heap.empty_chunks_;
        // Each record of the units starts in zero bytes: the class zero at
        // each unit, and no link at the unit 0.
        for (UnitIndex const unit : core::IndexRange<kUnitsPerChunk>{}) {
            static_cast<void>(start_window_slab_(claimed, chunk, unit));
        }
        auto const record = heap.chunk_records_.at(ChunkVoucher::chunk_of(chunk));
        record->set_role(ChunkRole::large_runs);
        record->set_free_units(kAllUnitsFree);
        SlabBuilt const first_unit =
            ChunkVoucher::slab_of(heap.chunk_records_, ChunkVoucher::chunk_of(chunk), kFirstUnit)
                .expect("the loop above built the record of each unit");
        heap.large_chunks_.heaps[kUnitsPerChunk - 1].insert(heap.slab_records_,
                                                            SlabHeap::prove_detached(heap.slab_records_, first_unit));
        heap.note_free_length_(kUnitsPerChunk);
        return first_unit;
    }

    // A slab of the class with each slot free, in the partial heap of the
    // class: an empty slab of its kind, or a fresh one, whose record is zero
    // bytes and so in no heap.
    [[nodiscard]] static core::Result<SlabBuilt, TakeRefusal> start_slab(HeapState& heap, ClaimedHeap const& claimed,
                                                                         SizeClass size_class) noexcept {
        SlabKind const kind = slab_kind_of(size_class);
        bool const is_small = kind == SlabKind::small;
        SlabHeap& empties = is_small ? heap.empty_small_ : heap.empty_medium_;
        CRUCIBLE_TRY(detached,
                     empties.pop_min(heap.slab_records_)
                         .match(
                             [&heap, kind](DetachedSlab empty) noexcept -> core::Result<DetachedSlab, TakeRefusal> {
                                 heap.count_started_slab_(empty.slab(), kind);
                                 return empty;
                             },
                             [&heap, &claimed,
                              is_small] [[gnu::always_inline]] () noexcept -> core::Result<DetachedSlab, TakeRefusal> {
                                 CRUCIBLE_TRY(fresh, is_small ? start_small_unit(heap, claimed)
                                                              : start_medium_chunk(heap, claimed));
                                 return SlabHeap::prove_detached(heap.slab_records_, fresh);
                             }));
        SlabBuilt const slab = detached.slab();
        start_bitmap(*heap.slab_records_.at(slab), size_class);
        heap.partial_.heaps[size_class.row().raw()].insert(heap.slab_records_, std::move(detached));
        return slab;
    }

    // The next unit of the chunk of small slabs as a fresh slab, in a fresh
    // chunk when the chunk of the heap has no unit left.  Its one caller holds the
    // body, so the start of a slab hands no Result over through memory.
    [[nodiscard, gnu::always_inline]] static core::Result<SlabBuilt, TakeRefusal>
    start_small_unit(HeapState& heap, ClaimedHeap const& claimed) noexcept {
        if (heap.front_.small_units_ == kUnitsPerChunk) {
            CRUCIBLE_TRY(fresh, claim_window_chunk_(claimed));
            heap.front_.small_chunk_ = fresh.chunk();
            heap.front_.small_units_ = 0;
            ++heap.front_.owned_chunks_;
        }
        // A start of a unit comes only when the heap holds no empty slab, so the
        // chunk is not in the count of the empty chunks, before or after it.
        UnitIndex const unit =
            UnitIndex::check(heap.front_.small_units_).expect("the units of a chunk of small slabs lie below 32");
        ++heap.front_.small_units_;
        // The owner check of the chunk gives its OwnedChunk again: one read of
        // the map on the start of a slab.
        AddressWord const first_byte{static_cast<std::uint64_t>(heap.front_.window_base_)
                                     + (std::uint64_t{heap.front_.small_chunk_.raw()} << kChunkShift)};
        OwnedChunk const chunk =
            OwnedChunk::check(heap.chunk_map(), first_byte, heap.front_.window_base_,
                              heap_of(heap.self()).expect("a heap that starts a slab has the entry of a heap"))
                .expect("the heap owns its chunk of small slabs");
        SlabBuilt const slab = start_window_slab_(claimed, chunk, unit);
        move_page_sets(heap, chunk, slab, SlabKind::small, run_bits(unit, 1));
        return slab;
    }

    // A fresh medium slab of a whole chunk.
    [[nodiscard]] static core::Result<SlabBuilt, TakeRefusal> start_medium_chunk(HeapState& heap,
                                                                                 ClaimedHeap const& claimed) noexcept {
        CRUCIBLE_TRY(chunk, claim_window_chunk_(claimed));
        ++heap.front_.owned_chunks_;
        SlabBuilt const slab = start_window_slab_(claimed, chunk, kFirstUnit);
        move_page_sets(heap, chunk, slab, SlabKind::medium, static_cast<std::uint32_t>(kEachUnit));
        return slab;
    }

    // Moves the clean fact of the units of a slab that starts from the record of
    // the chunk into the record of the slab, which starts with no aged page and
    // no clean one (the page sets of foundation/alloc/Metadata.h).  The slab also
    // gets the bits of the boxes that can hold a page of its units (the box marks
    // there).  Complexity: O(1), at most kPageSetWords stores.
    static void move_page_sets(HeapState const& heap, OwnedChunk chunk, SlabBuilt slab, SlabKind kind,
                               std::uint32_t units) noexcept {
        auto const of_chunk = heap.chunk_records_.at(ChunkVoucher::chunk_of(chunk));
        auto const record = heap.slab_records_.at(slab);
        record->set_box_marks(of_chunk->box_marks());
        if (!of_chunk->take_units(units)) return;
        for (std::size_t raw = 0; raw < page_words_of(kind); ++raw) {
            record->set_page_word(PageSet::clean, kind, PageWordIndex::mask(raw), PageBits{~std::uint64_t{0}});
        }
    }
};

core::Result<AddressWord, TakeRefusal> take_slot_(SizeClass size_class) noexcept {
    return RefillDoor::take(current_front(), size_class);
}

}  // namespace detail

AddressWord HeapFront::refill_(SizeClass size_class) noexcept {
    return detail::RefillDoor::take_or(*this, size_class,
                                       [](TakeRefusal refusal) noexcept -> AddressWord { die_take_refused(refusal); });
}

AddressWord HeapFront::try_refill_(SizeClass size_class) noexcept {
    return detail::RefillDoor::take_or(*this, size_class, [](TakeRefusal) noexcept { return AddressWord{0}; });
}

void HeapState::file_large_chunk_(SlabBuilt chunk, UnitMap before, UnitMap after) noexcept {
    std::size_t const longest_before = free_units_of(before).longest_run().raw();
    std::size_t const longest_after = free_units_of(after).longest_run().raw();
    if (longest_before == longest_after) return;
    // A free run of each unit is a chunk with no live run (the empty chunks).
    if (longest_before == kUnitsPerChunk) --empty_chunks_;
    if (longest_after == kUnitsPerChunk) ++empty_chunks_;
    // A chunk with no free unit is in no slab heap.  A take of its last free
    // unit and a later give-back are two calls, so the record mint proves the
    // full chunk detached at the give-back.
    DetachedSlab detached = longest_before != 0 ? large_chunks_.heaps[longest_before - 1].remove(slab_records_, chunk)
                                                : SlabHeap::prove_detached(slab_records_, chunk);
    if (longest_before != 0) note_free_length_(longest_before);
    if (longest_after == 0) {
        std::move(detached).end("a chunk with no free unit is in no slab heap");
        return;
    }
    large_chunks_.heaps[longest_after - 1].insert(slab_records_, std::move(detached));
    note_free_length_(longest_after);
}

void HeapState::file_empty_slab_(DetachedSlab detached, SlabKind kind) noexcept {
    if (kind == SlabKind::medium) {
        ++empty_chunks_;
        empty_medium_.insert(slab_records_, std::move(detached));
        return;
    }
    auto const chunk = chunk_records_.at(ChunkVoucher::chunk_of(detached.slab()));
    chunk->add_empty_slab();
    if (chunk->holds_only_empty_slabs()) ++empty_chunks_;
    empty_small_.insert(slab_records_, std::move(detached));
}

void HeapState::count_started_slab_(SlabBuilt slab, SlabKind kind) noexcept {
    if (kind == SlabKind::medium) {
        --empty_chunks_;
        return;
    }
    auto const chunk = chunk_records_.at(ChunkVoucher::chunk_of(slab));
    if (chunk->holds_only_empty_slabs()) --empty_chunks_;
    chunk->remove_empty_slab();
}

void HeapState::detach_empty_chunk_(ChunkBuilt chunk) noexcept {
    constexpr core::TextView kReason{"the chunk of the slab goes to the source"};
    // A different heap can write to the chunk soon, so no call may drop its pages after that, and no late
    // read of an answer may write into its records.
    if (has_filled_box_()) [[unlikely]]
        clear_boxes_of_chunk_(ChunkIndex{chunk.index().raw()});
    SlabBuilt const first = ChunkVoucher::slab_of(chunk_records_, chunk, kFirstUnit)
                                .expect("an empty chunk holds the record of its unit 0");
    if (chunk_records_.at(chunk)->role() == ChunkRole::large_runs) {
        large_chunks_.heaps[kUnitsPerChunk - 1].remove(slab_records_, first).end(kReason);
        note_free_length_(kUnitsPerChunk);
    } else if (slab_records_.at(first)->heap_mark() == empty_medium_.id()) {
        empty_medium_.remove(slab_records_, first).end(kReason);
    } else {
        for (UnitIndex const unit : core::IndexRange<kUnitsPerChunk>{}) {
            for (SlabBuilt const slab : ChunkVoucher::slab_of(chunk_records_, chunk, unit)) {
                empty_small_.remove(slab_records_, slab).end(kReason);
            }
        }
        // The units of the chunk that no slab took go with it, so the next small
        // slab starts a chunk.
        if (chunk.index().raw() == front_.small_chunk_.raw()) front_.small_units_ = kUnitsPerChunk;
    }
    --empty_chunks_;
    --front_.owned_chunks_;
}

void HeapState::give_surplus_chunks_(std::uint32_t kept) noexcept {
    HeapId const self_id = heap_of(self()).expect("a claimed heap has the entry of a heap");
    while (empty_chunks_ > kept) {
        // The unit 0 of each chosen chunk, in the order of the addresses.
        std::size_t const wanted = core::min(std::size_t{empty_chunks_ - kept}, kSurplusBatch);
        core::FixedList<SlabBuilt, kSurplusBatch> highest{};
        auto const offer = [&highest, wanted](SlabBuilt first) noexcept { offer_highest(highest, wanted, first); };
        empty_medium_.visit_each(slab_records_, offer);
        large_chunks_.heaps[kUnitsPerChunk - 1].visit_each(slab_records_, offer);
        empty_small_.visit_each(slab_records_, [this, &offer](SlabBuilt slab) noexcept {
            // The unit 0 of a chunk of small slabs starts first, so it names each
            // empty chunk one time.
            if (slab.index().raw() % kUnitsPerChunk != 0) return;
            if (chunk_records_.at(ChunkVoucher::chunk_of(slab))->holds_only_empty_slabs()) offer(slab);
        });
        CRUCIBLE_FATAL_INVARIANT(highest.size() == wanted);
        core::FixedList<OwnedChunk, kSurplusBatch> given{};
        for (std::size_t rank = 0; rank < wanted; ++rank) {
            SlabBuilt const first = *highest.get(rank).expect("a rank below the size holds a slab");
            detach_empty_chunk_(ChunkVoucher::chunk_of(first));
            AddressWord const first_byte{slab_first_byte(front_.window_base_, first)};
            static_cast<void>(given
                                  .append(OwnedChunk::check(chunk_map(), first_byte, front_.window_base_, self_id)
                                              .expect("the heap owns the chunk of each of its slabs"))
                                  .expect("the list holds each chunk of the batch"));
        }
        detail::give_window_chunks_(claimed_(), given.view());
    }
}

core::Option<OwnedChunk> HeapState::take_empty_chunk_(SlabHeap& kept) noexcept {
    HeapId const self_id = heap_of(self()).expect("a claimed heap has the entry of a heap");
    AddressWord const window_base = front_.window_base_;
    auto const chunk_at = [this, window_base, self_id](SlabBuilt slab) noexcept {
        return core::Option<OwnedChunk>::some(
            OwnedChunk::check(chunk_map(), AddressWord{slab_first_byte(window_base, slab)}, window_base, self_id)
                .expect("the heap owns the chunk of each of its slabs"));
    };
    auto const is_before = [](SlabLink left, SlabLink right) noexcept {
        return !left.is_none() && (right.is_none() || left < right);
    };
    // An empty medium slab is a whole chunk, and the last slab heap of the
    // large runs holds the chunks with each unit free.
    SlabHeap const& empty_large = large_chunks_.heaps[kUnitsPerChunk - 1];
    while (is_before(empty_small_.min(), empty_medium_.min()) && is_before(empty_small_.min(), empty_large.min())) {
        SlabBuilt const lowest = empty_small_.min().built().expect("a slab heap that is not empty names a built slab");
        ChunkBuilt const chunk = ChunkVoucher::chunk_of(lowest);
        if (chunk_records_.at(chunk)->holds_only_empty_slabs()) {
            detach_empty_chunk_(chunk);
            return chunk_at(lowest);
        }
        // The empty slabs of a chunk with a live block go to kept, so the calls
        // read each chunk one time.
        for (UnitIndex const unit : core::IndexRange<kUnitsPerChunk>{}) {
            for (SlabBuilt const slab : ChunkVoucher::slab_of(chunk_records_, chunk, unit)) {
                if (slab_records_.at(slab)->heap_mark() != empty_small_.id()) continue;
                kept.insert(slab_records_, empty_small_.remove(slab_records_, slab));
            }
        }
    }
    SlabHeap const& whole = is_before(empty_medium_.min(), empty_large.min()) ? empty_medium_ : empty_large;
    for (SlabBuilt const lowest : whole.min().built()) {
        detach_empty_chunk_(ChunkVoucher::chunk_of(lowest));
        return chunk_at(lowest);
    }
    while (!kept.is_empty()) {
        empty_small_.insert(slab_records_, kept.pop_min(slab_records_).expect("the test above found a slab"));
    }
    return core::none;
}

core::ElementCount HeapState::take_slots_(SizeClass size_class, SlabBuilt slab, AddressWord* first,
                                          core::NonZeroCount wanted) noexcept {
    auto const meta = slab_records_.at(slab);
    std::uint64_t const base = slab_first_byte(front_.window_base_, slab);
    std::uint64_t const slot = detail::slot_facts_of(size_class).slot_bytes;
    std::uint64_t summary = static_cast<std::uint64_t>(meta->summary());
    std::size_t const count = wanted.raw();
    std::size_t taken = 0;
    // Each loop has one compare for each branch, because -fharden-compares
    // doubles a compound condition (design 6, PF2).  A set bit of the summary
    // names a word with a free slot, and the type of wanted proves at least
    // one block, so each turn of a loop takes one block before its tests.
    while (summary != 0) {
        auto const word = static_cast<std::uint32_t>(core::countr_zero(summary));
        BitmapWordIndex const index = BitmapWordIndex::check(word).expect("a bit of a summary names a word below 64");
        std::uint64_t bits = static_cast<std::uint64_t>(meta->bitmap_word(index));
        // The summary and the words are metadata in memory, so no type holds
        // their agreement.  The check runs one time for each word.
        CRUCIBLE_FATAL_INVARIANT(bits != 0);
        std::uint64_t const word_first_byte = base + std::uint64_t{word} * 64 * slot;
        for (;;) {
            auto const bit = static_cast<std::uint64_t>(core::countr_zero(bits));
            bits &= bits - 1;
            first[taken] = AddressWord{word_first_byte + bit * slot};
            ++taken;
            if (bits == 0) break;
            if (taken == count) break;
        }
        meta->set_bitmap_word(index, SlotBits{bits});
        if (bits == 0) summary &= summary - 1;
        if (taken == count) break;
    }
    std::uint16_t const free_before = meta->free_count().raw();
    // After this check, the difference is at most free_before, so it fits 16 bits.
    CRUCIBLE_FATAL_INVARIANT(taken <= free_before);
    std::uint16_t const free_after = core::wrapping_narrow<std::uint16_t>(std::size_t{free_before} - taken);
    meta->set_summary(SummaryBits{summary});
    meta->set_free_count(SlabSlotCount{free_after});
    // The page marks of a full slab stay as they are, and the give-back that frees
    // its first slot removes them (the page sets of foundation/alloc/Metadata.h).
    // A refill leaves at most one of its slabs with a free slot, so only that slab
    // pays the test for a mark.  The same test tells if a box can hold a page of the
    // slab.  A take that fills its slab asks that alone (the box marks there).
    if (free_after == 0) {
        if (meta->box_marks() != BoxMarks{}) [[unlikely]]
            detail::RefillDoor::leave_boxes(*this, slab, first, taken);
        detail::RefillDoor::detach_full_slab(*this, size_class, slab);
    } else if (meta->has_marks()) [[unlikely]] {
        detail::RefillDoor::end_marked_take(*this, slab, first, taken);
    }
    return core::ElementCount{taken};
}

HeapCensus HeapState::census() const noexcept {
    HeapCensus counts{};
    if (is_sentinel(*this)) return counts;
    std::size_t const claimed = detail::claimed_window_chunks_(claimed_()).raw();
    HeapId const self_id = heap_of(self()).expect("a heap past the sentinel has the entry of a heap");
    AddressWord const window_base = front_.window_base_;
    std::size_t chunks = 0;
    std::size_t slabs = 0;
    std::size_t taken = 0;
    std::size_t empty = 0;
    std::size_t partial = 0;
    std::size_t full = 0;
    std::size_t chunks_with_taken = 0;
    std::size_t wrong_bitmaps = 0;
    std::size_t large_chunks = 0;
    std::size_t large_runs = 0;
    std::size_t large_with_free = 0;
    std::size_t wrong_maps = 0;
    for (std::size_t raw = 0; raw < claimed; ++raw) {
        ChunkIndex const index{static_cast<std::uint32_t>(raw)};
        if (is_guard_chunk(index)) continue;
        AddressWord const first_byte{static_cast<std::uint64_t>(window_base) + (std::uint64_t{raw} << kChunkShift)};
        core::Option<OwnedChunk> owned = OwnedChunk::check(chunk_map(), first_byte, window_base, self_id);
        if (owned.is_none()) continue;
        OwnedChunk const chunk = std::move(owned).expect("the test above found a chunk of the heap");
        ++chunks;
        ChunkBuilt const chunk_built = ChunkVoucher::chunk_of(chunk);
        auto const record = chunk_records_.at(chunk_built);
        if (record->role() == ChunkRole::large_runs) {
            UnitMap const map = record->free_units();
            RunCover const cover = cover_of(chunk_records_, slab_records_, chunk_built, map);
            ++large_chunks;
            large_runs += cover.runs;
            taken += cover.runs;
            if (cover.runs != 0) ++chunks_with_taken;
            if (map != UnitMap{}) ++large_with_free;
            if (!cover.is_sound) ++wrong_maps;
            continue;
        }
        // Each unit with a built record holds a slab: the started units of a
        // chunk of small slabs, and the unit 0 of a medium slab.
        bool has_taken = false;
        for (UnitIndex const unit : core::IndexRange<kUnitsPerChunk>{}) {
            core::Option<SlabBuilt> built = ChunkVoucher::slab_of(chunk_records_, chunk_built, unit);
            if (built.is_none()) continue;
            auto const meta = slab_records_.at(std::move(built).expect("the test above found the record"));
            std::size_t const slots = detail::slot_facts_of(meta->size_class()).slab_slots;
            std::size_t const free = meta->free_count().raw();
            ++slabs;
            taken += slots - free;
            if (free == slots) {
                ++empty;
            } else if (free == 0) {
                ++full;
            } else {
                ++partial;
            }
            has_taken = has_taken || free != slots;
            if (!is_bitmap_sound(*meta)) ++wrong_bitmaps;
        }
        if (has_taken) ++chunks_with_taken;
    }
    std::size_t binned = 0;
    for (SizeClassKey const key : core::IndexRange<kSizeClassCount>{}) {
        binned += front_.bin_blocks(SizeClass::of_key(key)).raw();
    }
    std::size_t partial_heaps = 0;
    for (std::uint32_t value = 1; value <= kLastMediumClass; ++value) {
        partial_heaps += partial_.heaps[value].count(slab_records_).raw();
    }
    std::size_t large_heap_chunks = 0;
    std::uint32_t lengths = 0;
    for (SlabHeap const& chunks_of_run : large_chunks_.heaps) {
        std::size_t const found = chunks_of_run.count(slab_records_).raw();
        large_heap_chunks += found;
        lengths = lengths >> 1 | (found != 0 ? std::uint32_t{1} << (kUnitsPerChunk - 1) : 0U);
    }
    counts.chunks_ = core::ElementCount{chunks};
    counts.slabs_ = core::ElementCount{slabs};
    counts.taken_slots_ = core::ElementCount{taken};
    counts.binned_blocks_ = core::ElementCount{binned};
    counts.envelope_refills_ = core::ElementCount{front_.envelope_refills_};
    std::size_t waiting = 0;
    for (EnvelopeLink const& front : waiting_) {
        EnvelopeLink link = front;
        while (!link.is_none()) {
            auto const envelope =
                detail::envelope_view_().at(link.built().expect("the loop above holds a link of an envelope"));
            waiting += envelope->count.raw();
            link = envelope->next_listed;
        }
    }
    counts.waiting_blocks_ = core::ElementCount{waiting};
    counts.open_envelopes_ = core::ElementCount{front_.open_envelopes_};
    counts.ticks_ = ticks();
    std::size_t keyed = 0;
    for (OutboxSlot const& slot : outbox_) {
        if (!slot.key.is_none()) ++keyed;
    }
    counts.keyed_slots_ = core::ElementCount{keyed};
    counts.empty_slabs_ = core::ElementCount{empty};
    counts.partial_slabs_ = core::ElementCount{partial};
    counts.full_slabs_ = core::ElementCount{full};
    counts.empty_heap_slabs_ =
        core::ElementCount{empty_small_.count(slab_records_).raw() + empty_medium_.count(slab_records_).raw()};
    counts.partial_heap_slabs_ = core::ElementCount{partial_heaps};
    counts.chunks_with_taken_slots_ = core::ElementCount{chunks_with_taken};
    std::size_t const wrong_owned = std::size_t{front_.owned_chunks_} == chunks ? 0 : 1;
    std::size_t const wrong_empty = std::size_t{empty_chunks_} == chunks - chunks_with_taken ? 0 : 1;
    std::size_t const wrong_lengths = free_lengths_ == lengths ? 0 : 1;
    counts.wrong_chunk_counts_ = core::ElementCount{wrong_owned + wrong_empty + wrong_lengths};
    counts.slabs_with_wrong_bitmap_ = core::ElementCount{wrong_bitmaps};
    counts.large_chunks_ = core::ElementCount{large_chunks};
    counts.large_runs_ = core::ElementCount{large_runs};
    counts.large_chunks_with_free_units_ = core::ElementCount{large_with_free};
    counts.large_heap_chunks_ = core::ElementCount{large_heap_chunks};
    counts.large_chunks_with_wrong_map_ = core::ElementCount{wrong_maps};
    counts.boxed_units_with_no_mark_ = count_boxed_units_with_no_mark_();
    return counts;
}

core::ElementCount HeapState::count_boxed_units_with_no_mark_() const noexcept {
    std::size_t with_no_mark = 0;
    if (!has_open_box_()) return core::ElementCount{with_no_mark};
    for (BoxPlace const place : core::IndexRange<kBoxesOfHeap>{}) {
        if (!run_boxes_().is_open_at(place)) continue;
        for (BoxedRun const& run : run_boxes_().at(place).runs()) {
            ChunkBuilt const chunk = ChunkVoucher::chunk_of(owned_chunk_(run.chunk()));
            auto const record = chunk_records_.at(chunk);
            // A medium slab holds each unit of its chunk.  Its class tells it, and a free large run has none.
            bool is_medium = false;
            for (SlabBuilt const slab : ChunkVoucher::slab_of(chunk_records_, chunk, kFirstUnit))
                for (SizeClass const size_class : slab_records_.at(slab)->size_class())
                    is_medium = slab_kind_of(size_class) == SlabKind::medium;
            std::size_t const last_unit = (run.first().raw() + run.count() - 1) / kPagesPerUnit;
            for (std::size_t unit = run.first().raw() / kPagesPerUnit; unit <= last_unit; ++unit) {
                BoxMarks marks = record->box_marks();
                if (record->role() == ChunkRole::slabs) {
                    UnitIndex const of_slab = is_medium ? kFirstUnit : UnitIndex::mask(unit);
                    for (SlabBuilt const slab : ChunkVoucher::slab_of(chunk_records_, chunk, of_slab))
                        marks = slab_records_.at(slab)->box_marks();
                }
                if (without_marks(mark_of(place), marks) != BoxMarks{}) ++with_no_mark;
            }
        }
    }
    return core::ElementCount{with_no_mark};
}

}  // namespace foundation::alloc
