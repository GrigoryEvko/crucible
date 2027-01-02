// The cells of the programs of real size (bench_alloc_cells_table.h, the patterns
// program_...).  bench_alloc_cells_programs.h holds their takes and gives.
//
// Pages
//   A program of 20 GiB does not fit on each host, so a cell writes one word in each
//   64 KiB of a block.  An allocator that looks which pages the program wrote thus sees
//   a program that fills its blocks.  The cell takes each block and marks the pages that
//   the program would write: each page from the first byte of the block to its last
//   one, with one bit for each page of 4 KiB.  A page that two blocks use one after
//   the other counts one time.  So the peak is the bytes of all pages that some
//   block used, which is the resident memory of a program that writes each of its
//   blocks, while the allocator gives no page back to the kernel.
//   The count knows no page that goes back.  An allocator that gives pages back
//   while the program runs has a lower resident memory than the peak here.
//
// Address
//   An UnwrittenBytes gives no address, because a read of its bytes has no value.
//   The cell needs the number of the address alone, so it reads the word that holds
//   it.  A block that the cell wrote shows at the start that this is the word.
//
// Threads
//   One thread does the work, as the one thread of the programs did.

#include "bench_alloc_cells_programs.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/AlignedBytes.h>
#include <foundation/alloc/Layout.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/AlignedBytes.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_alloc_cells_process.h"
#include "bench_alloc_cells_table.h"
#include "bench_harness.h"

namespace alloc_cells {

namespace {

using Unwritten = ::foundation::UnwrittenBytes<kNatural>;

constexpr std::size_t kPageBytes = 4096;
constexpr std::size_t kWrittenStep = 64 * kKibibyte;
constexpr std::size_t kUnitBytes = 2 * kMebibyte;
constexpr std::size_t kUnitPages = kUnitBytes / kPageBytes;
constexpr std::size_t kWordPages = 64;

// The most units of 2 MiB that the blocks of a program touch: 64 GiB.
constexpr std::size_t kMostUnits = std::size_t{1} << 15;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[address-of-unwritten]: a block with no written byte gives no address, and the cell counts its pages")
// The number of the address of the first byte of a block.
[[nodiscard]] std::uint64_t address_of(Unwritten const& block) noexcept {
    std::uint64_t address = 0;
    __builtin_memcpy(&address, static_cast<void const*>(&block), sizeof(address));
    return address;
}
// The number of the address of the first byte of a written block.
[[nodiscard]] std::uint64_t address_of(Block const& block) noexcept {
    return __builtin_bit_cast(std::uintptr_t, &*block.view().begin());
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The pages that the blocks of a program used: a table of the units of 2 MiB, each
// with one bit for each of its pages.  The key of a unit is its number, and the
// search goes on to the next place while a different unit stands there.
class UsedPages final {
public:
    UsedPages() noexcept
        : units_{::fixy::mint_heap_array(
              kCtx.cap().alloc, ::fixy::HeapCount<Unit>::expect_fits(kMostUnits, "the table of the units of a program"),
              Unit{})} {}

    // Marks each page of a run of bytes.  Complexity: linear in the units of the run.
    void mark(std::uint64_t first, std::uint64_t bytes) noexcept {
        std::uint64_t const end_page = (first + bytes + kPageBytes - 1) / kPageBytes;
        for (std::uint64_t page = first / kPageBytes; page < end_page;) {
            std::uint64_t const unit = page / kUnitPages;
            std::uint64_t const end = ::fixy::min((unit + 1) * kUnitPages, end_page);
            mark_in_unit_(unit, page % kUnitPages, end - unit * kUnitPages);
            page = end;
        }
    }

    [[nodiscard]] std::uint64_t bytes() const noexcept { return count_ * kPageBytes; }

private:
    struct Unit final {
        // The number of the unit, or 0 for a place with none.  No block stands in
        // the first unit of the address space.
        std::uint64_t number = 0;
        ::fixy::FixedArray<std::uint64_t, kUnitPages / kWordPages> pages{};
    };

    // The unit leaves the table for the change, because an array lends no element that
    // its owner writes.
    void mark_in_unit_(std::uint64_t number, std::uint64_t first, std::uint64_t end) noexcept {
        std::size_t const place = place_of_(number);
        Unit unit = units_.exchange(place, Unit{});
        unit.number = number;
        for (auto const word : unit.pages.indices()) {
            std::uint64_t const low = word.raw() * kWordPages;
            std::uint64_t const from = ::fixy::max(first, low);
            std::uint64_t const to = ::fixy::min(end, low + kWordPages);
            if (from >= to) continue;
            std::uint64_t const mask = (~std::uint64_t{0} >> (kWordPages - (to - from))) << (from - low);
            std::uint64_t const before = unit.pages.at(word);
            count_ += ::fixy::wrapping_narrow<std::uint64_t>(::fixy::popcount(mask & ~before));
            unit.pages.set(word, before | mask);
        }
        static_cast<void>(units_.exchange(place, unit));
    }

    // The place of a unit, or the free place that it takes.
    [[nodiscard]] std::size_t place_of_(std::uint64_t number) const noexcept {
        std::size_t place = (number * 0x9E3779B97F4A7C15u) >> 49;
        for (std::size_t steps = 0; steps < kMostUnits; ++steps) {
            std::uint64_t const held =
                units_.view().get(place).expect("a place is below the count of the table")->number;
            if (held == number || held == 0) return place;
            place = (place + 1) % kMostUnits;
        }
        ::fixy::fatal("a program touches more than {} units of 2 MiB", kMostUnits);
    }

    ::fixy::HeapArray<Unit> units_;
    std::uint64_t count_ = 0;
};

// The blocks of a program, in the order of their takes.
class ProgramBlocks final {
public:
    explicit ProgramBlocks(std::size_t takes) noexcept
        : blocks_{::fixy::mint_heap_array_with<::fixy::Option<Unwritten>>(
              kCtx.cap().alloc,
              ::fixy::HeapCount<::fixy::Option<Unwritten>>::expect_fits(takes, "the table of the blocks of a program"),
              [](std::size_t) noexcept { return ::fixy::Option<Unwritten>{}; })} {}

    void take(std::size_t bytes) noexcept {
        Unwritten block = ::foundation::mint_aligned_bytes(kCtx.cap().alloc, block_bytes(bytes));
        pages_.mark(address_of(block), bytes);
        write_words(block, bytes, kWrittenStep);
        live_ += bytes;
        live_peak_ = ::fixy::max(live_peak_, live_);
        static_cast<void>(blocks_.exchange(count_, ::fixy::some(std::move(block))));
        ++count_;
    }

    // Gives the block back that was taken age takes ago.
    void give(std::size_t age) noexcept {
        ::fixy::Option<Unwritten> block = blocks_.exchange(count_ - age, ::fixy::Option<Unwritten>{});
        live_ -= std::move(block).expect("a program gives a block back one time").size();
    }

    [[nodiscard]] std::uint64_t live_peak() const noexcept { return live_peak_; }
    [[nodiscard]] std::uint64_t used_bytes() const noexcept { return pages_.bytes(); }

private:
    ::fixy::HeapArray<::fixy::Option<Unwritten>> blocks_;
    UsedPages pages_{};
    std::size_t count_ = 0;
    std::uint64_t live_ = 0;
    std::uint64_t live_peak_ = 0;
};

// Does the steps of one turn (the text of the steps).
void run_turn(ProgramBlocks& blocks, ProgramTurn const& turn) noexcept {
    std::size_t age = 0;
    std::size_t scale = 1;
    bool has_more_digits = false;
    for (char const step : *kProgramSteps.view().get(turn.steps).expect("a turn names a row of the steps")) {
        if (step >= 'A' && step <= 'Z') {
            std::size_t const size = turn.first_size + ::fixy::wrapping_narrow<std::size_t>(step - 'A');
            blocks.take(*kProgramSizes.view().get(size).expect("a turn has each size that its steps name"));
        } else if (step == ',') {
            has_more_digits = true;
        } else {
            age += ::fixy::wrapping_narrow<std::size_t>(step - 'a') * scale;
            scale *= 26;
            if (has_more_digits) {
                has_more_digits = false;
                continue;
            }
            blocks.give(age);
            age = 0;
            scale = 1;
        }
    }
}

}  // namespace

// Each block has 16 bytes or more, and its size is a whole count of words from there on.
void write_words(::foundation::UnwrittenBytes<kNatural> const& block, std::size_t bytes, std::size_t step) noexcept {
    for (std::size_t offset = 0; offset + sizeof(std::uint64_t) <= bytes; offset += step)
        ::foundation::heap::RawHeap::write_first_word(kCtx.cap(),
                                                      ::foundation::alloc::AddressWord{address_of(block) + offset}, 1);
}

void check_address() noexcept {
    Unwritten block = ::foundation::mint_aligned_bytes(kCtx.cap().alloc, block_bytes(kSmallBytes));
    std::uint64_t const address = address_of(block);
    if (address_of(std::move(block).fill(std::uint8_t{1})) != address)
        ::fixy::fatal("the first word of a block is not its address");
}

ProgramCounts run_program(Cell const& cell) noexcept {
    check_address();
    std::size_t takes = 0;
    ::fixy::View<ProgramTurn const> const turns = turns_of(cell.pattern);
    for (ProgramTurn const& turn : turns)
        takes += turn.takes;
    ProgramBlocks blocks{takes};
    static_cast<void>(read_process());
    Reading const base = read_process();
    Reading most = base;
    for (ProgramTurn const& turn : turns) {
        run_turn(blocks, turn);
        most = most_of(most, read_process());
    }
    if (blocks.live_peak() != cell.total.raw())
        ::fixy::fatal("a program of {} bytes had {} live bytes at its peak", cell.total.raw(), blocks.live_peak());
    return ProgramCounts{.peak = blocks.used_bytes(),
                         .mapped_peak = most.mapped - base.mapped,
                         .live_peak = blocks.live_peak(),
                         .mappings = most.mappings - base.mappings};
}

}  // namespace alloc_cells
