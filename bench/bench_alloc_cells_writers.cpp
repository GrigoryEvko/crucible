// The cells of the programs that write only a part of their blocks
// (bench_alloc_cells_table.h, the patterns writes_...).
//
// Work
//   The blocks have drawn sizes from 4 MiB to one byte less than 64 MiB, as many of
//   each power of two.  The program takes them until the total stands.  Then each step
//   draws a size, gives drawn blocks back until the total has room, and takes and
//   writes the new block.  Each program has the same takes and gives, so only the
//   written part differs.
//   The part starts at the first byte: one word, a tenth, a half, or the whole block.  The
//   program writes one word into each page of it.  In the mixed program, a draw makes
//   about each second block a full one, and the others get one word.  The program that
//   changes writes one word of each block for the first third of the steps, and each page
//   of each later block.
//
// Values
//   An allocator can place the blocks as if each one were full.  Then a program that
//   writes little takes a page fault at nearly each take, and the pages of all the
//   earlier places stay in the process.  The faults and the peak show it, and no cell
//   with full blocks does.
//   An allocator that learns what the program writes has pages at the places of the time
//   before.  The faults of the program that changes show if its later blocks get them.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/AlignedBytes.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_alloc_cells_process.h"
#include "bench_alloc_cells_table.h"

namespace alloc_cells {

namespace {

constexpr std::size_t kSteps = 2000;
// The steps of the program that changes, before it fills its blocks.
constexpr std::size_t kStepsOfWord = kSteps / 3;
// The steps from one reading of the process to the next one.
constexpr std::size_t kStepsOfReading = 50;
constexpr std::size_t kMostLive = 1024;
constexpr MixedSizes kSizes{.least = 4 * kMebibyte, .powers = 4};
constexpr std::size_t kPageBytes = 4096;

using bench_blocks::Unwritten;
using bench_blocks::write_words;

// The slots of the blocks, for MixedBlocks.
class PartlyWritten final {
public:
    explicit PartlyWritten(Pattern pattern) noexcept
        : pattern_{pattern},
          blocks_{::fixy::mint_heap_array_with<::fixy::Option<Unwritten>>(
              kCtx.cap().alloc,
              ::fixy::HeapCount<::fixy::Option<Unwritten>>::expect_fits(kMostLive, "the table of the live blocks"),
              [](std::size_t) noexcept { return ::fixy::Option<Unwritten>{}; })} {}

    [[nodiscard]] Unwritten take(std::size_t bytes) noexcept {
        Unwritten block = ::foundation::mint_aligned_bytes(kCtx.cap().alloc, block_bytes(bytes));
        write_words(block, written_of_(bytes), kPageBytes);
        live_ += bytes;
        live_peak_ = ::fixy::max(live_peak_, live_);
        return block;
    }
    void keep(std::size_t position, Unwritten block) noexcept {
        if (blocks_.exchange(position, ::fixy::some(std::move(block))).is_some())
            ::fixy::fatal("a program keeps a block only in an empty slot");
    }
    [[nodiscard]] Unwritten release(std::size_t position) noexcept {
        return blocks_.exchange(position, ::fixy::Option<Unwritten>{}).expect("a program gives only a live block");
    }
    void give(Unwritten block) noexcept { live_ -= block.size(); }
    // The program that changes writes each page of each later block.
    void fill_later_blocks() noexcept { fills_blocks_ = true; }

    [[nodiscard]] std::uint64_t live_peak() const noexcept { return live_peak_; }

private:
    [[nodiscard]] std::size_t written_of_(std::size_t bytes) noexcept {
        constexpr std::size_t kWord = sizeof(std::uint64_t);
        if (pattern_ == Pattern::writes_word) return kWord;
        if (pattern_ == Pattern::writes_tenth) return bytes / 10;
        if (pattern_ == Pattern::writes_half) return bytes / 2;
        if (pattern_ == Pattern::writes_mixed) return draws_.next() % 2 == 0 ? bytes : kWord;
        if (pattern_ == Pattern::writes_word_then_all) return fills_blocks_ ? bytes : kWord;
        return bytes;
    }

    Pattern pattern_;
    Draws draws_{1};
    ::fixy::HeapArray<::fixy::Option<Unwritten>> blocks_;
    std::uint64_t live_ = 0;
    std::uint64_t live_peak_ = 0;
    bool fills_blocks_ = false;
};

}  // namespace

ProgramCounts run_writer(Cell const& cell) noexcept {
    bench_blocks::check_address();
    PartlyWritten place{cell.pattern};
    static_cast<void>(read_process());
    Reading const base = read_process();
    MixedBlocks blocks{cell.total.raw(), 0, kSizes};
    blocks.fill(place);
    Reading most = most_of(base, read_process());
    for (std::size_t step = 1; step <= kSteps; ++step) {
        blocks.turn_over(place);
        if (step == kStepsOfWord) place.fill_later_blocks();
        if (step % kStepsOfReading == 0) most = most_of(most, read_process());
    }
    blocks.empty(place);
    if (place.live_peak() != cell.total.raw())
        ::fixy::fatal("a program of {} bytes had {} live bytes at its peak", cell.total.raw(), place.live_peak());
    return ProgramCounts{.peak = most.resident - base.resident,
                         .mapped_peak = most.mapped - base.mapped,
                         .live_peak = place.live_peak(),
                         .mappings = most.mappings - base.mappings,
                         .faults = most.faults - base.faults};
}

}  // namespace alloc_cells
