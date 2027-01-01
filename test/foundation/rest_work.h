#pragma once

// The work of a thread whose heap comes to rest, and the flips of the purger of the process, for the tests of the
// visits (the visits of foundation/alloc/HeapState.h).
//
//   flip(test, news)            the steps of the purger up to its next flip, which each heap hears of when the call names
//                               no news.  Without a flip after kMostSteps steps, the process ends, so a purge that never
//                               flips is a failure and no hang
//   visit_up_to_the_flip(test, news)
//                               the same, with the count of the pages of heaps at rest that the visits offered
//   tell_period(test)           the news of a period with no flip
//   offer_ready(test, wanted)   the steps of the purger that offer pages before a hit of a limit, with the count of the
//                               pages that the visits offered
//   Work                       the takes and the releases of a thread.  Each block holds its number
//   Offsets, count_frames       the places of the blocks of a thread, and the pages of them that have a frame
//   count_frames_in_a_shortage  the same after a shortage, in which the kernel takes offered pages of them
//   fits_to_offers(frames, offered)
//                               true when so many offers of the purger can leave so many frames in a shortage

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Root.h>
#include <foundation/heap/RawHeap.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkPurger.h>
#include <foundation/effects/Effect.h>

#include "chunk_frames.h"
#include "offered_pages.h"

#include <cstddef>
#include <cstdint>

namespace crucible::test {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::foundation::heap::RawHeap;

[[nodiscard]] inline TestRunnerCtx test_ctx() noexcept { return TestRunnerCtx{::foundation::effects::testing::test()}; }

// The blocks of a thread: 4 MiB of blocks of 1 KiB, four on each page.  One of kBlocksForOneLive stays live.
inline constexpr std::size_t kBlocks = 4096;
inline constexpr std::size_t kBlocksForOneLive = 64;
inline constexpr std::size_t kLiveBlocks = kBlocks / kBlocksForOneLive;
// A step that is odd goes over each block one time.
inline constexpr std::size_t kStride = 1597;
using BlockIndex = core::Index<kBlocks>;
using Blocks = core::FixedArray<alloc::AddressWord, kBlocks>;

// The flips after which the kernel has the offer of each free page of a heap at rest: the flips to rest, one for each
// step of the purger in the heap, and one more.
inline constexpr std::uint32_t kFlips = alloc::kFlipsToRest + alloc::kStepsAtRest + 1;

// The steps of a flip that no test comes near.  A step walks one chunk of some heaps at least.
inline constexpr std::uint32_t kMostSteps = 20000;

[[nodiscard]] inline alloc::SizeClass class_of_test() noexcept {
    return alloc::class_of_rounded_bytes(core::ByteCount{std::size_t{1024}}).expect("1 KiB has a class");
}

[[nodiscard]] inline alloc::HeapState& heap_of_thread() noexcept {
    return alloc::claim_thread_heap(::foundation::effects::testing::test().alloc);
}

// More pages than a test has.
inline constexpr std::uint64_t kManyPages = std::uint64_t{1} << 40;

// Lets the visits of the purger offer so many pages, as after a look of the memory helper that found them missing, and
// so many offered pages in the count of the kernel.
inline void make_memory_scarce(std::uint64_t missing = kManyPages, std::uint64_t listed = kManyPages) noexcept {
    alloc::process_shortage.note_look(missing, listed);
}

// The steps of the purger up to the next flip, with the count of the pages that its visits offered.
[[nodiscard]] inline std::size_t visit_up_to_the_flip(TestRunnerCtx const& test,
                                                      alloc::FlipNews news = alloc::FlipNews::heaps_too) noexcept {
    // The thread of the heap took its last page faults just before, on another CPU.
    settle_new_pages();
    std::size_t pages = 0;
    bool has_flipped = false;
    for (std::uint32_t steps = 0; !has_flipped; ++steps) {
        if (steps == kMostSteps) core::fatal("the purge made {} steps with no flip", steps);
        bool const has_purger =
            ::fixy::pages::with_host_chunk_purger(test, [&test, news, &has_flipped, &pages](auto& purger) noexcept {
                alloc::PurgeStep const step = purger.step(test, news);
                pages += step.census.offered_pages.raw();
                has_flipped = step.progress == alloc::PurgeProgress::flipped;
            });
        CRUCIBLE_TEST_ASSERT(test, has_purger);
    }
    return pages;
}

inline void flip(TestRunnerCtx const& test, alloc::FlipNews news = alloc::FlipNews::heaps_too) noexcept {
    static_cast<void>(visit_up_to_the_flip(test, news));
}

// Tells the heaps that a period passed, with no flip, as the memory helper of a program with no setting does.
inline void tell_period(TestRunnerCtx const& test) noexcept {
    bool const has_purger = ::fixy::pages::with_host_chunk_purger(
        test, [&test](::fixy::pages::HostChunkPurger& purger) noexcept { purger.tell_period(test); });
    CRUCIBLE_TEST_ASSERT(test, has_purger);
}

// Lets the visits offer so many pages, as the memory helper does after a period.  No step returns a chunk or a span.
[[nodiscard]] inline std::size_t offer_ready(TestRunnerCtx const& test, std::size_t wanted) noexcept {
    // The thread of the heap took its last page faults just before, on another CPU.
    settle_new_pages();
    std::size_t pages = 0;
    for (std::uint32_t steps = 0; steps < kMostSteps; ++steps) {
        alloc::PurgeStep step{};
        bool const has_purger =
            ::fixy::pages::with_host_chunk_purger(test, [&test, &step, wanted, pages](auto& purger) noexcept {
                step = purger.offer_ready(test, core::ElementCount{core::saturating_sub(wanted, pages)});
            });
        CRUCIBLE_TEST_ASSERT(test, has_purger && step.census.returned_bytes.raw() == 0);
        pages += step.census.offered_pages.raw();
        if (step.progress == alloc::PurgeProgress::flipped) return pages;
    }
    core::fatal("the visits made {} steps with no end", kMostSteps);
}

// The flips of a whole rest, with the count of the pages that the visits offered in all of them.
[[nodiscard]] inline std::size_t visit_for_a_rest(TestRunnerCtx const& test) noexcept {
    std::size_t pages = 0;
    for (std::uint32_t count = 0; count < kFlips; ++count)
        pages += visit_up_to_the_flip(test);
    return pages;
}

class Work final {
public:
    explicit Work(alloc::HeapState& heap) noexcept : heap_{heap} {}

    void fill(Blocks& blocks) noexcept {
        for (BlockIndex const index : core::IndexRange<kBlocks>{})
            blocks.set(index, take(index.raw()));
    }
    // Frees each block but the live ones, in an order that is far from the one of the addresses.
    void free_most(Blocks const& blocks) noexcept {
        for (std::size_t step = 0; step < kBlocks; ++step) {
            BlockIndex const index = BlockIndex::mask(step * kStride);
            if (is_live(index)) continue;
            CRUCIBLE_TEST_ASSERT(test_ctx(), read(blocks.at(index)) == index.raw());
            RawHeap::release(::foundation::effects::testing::test(), heap_, class_of_test(), blocks.at(index));
        }
    }
    // Frees each block that is_wanted(index) names.
    template <class IsWanted>
    void free_where(Blocks const& blocks, IsWanted const& is_wanted) noexcept {
        for (BlockIndex const index : core::IndexRange<kBlocks>{}) {
            if (!is_wanted(index)) continue;
            CRUCIBLE_TEST_ASSERT(test_ctx(), read(blocks.at(index)) == index.raw());
            RawHeap::release(::foundation::effects::testing::test(), heap_, class_of_test(), blocks.at(index));
        }
    }
    void refill(Blocks& blocks) noexcept {
        for (BlockIndex const index : core::IndexRange<kBlocks>{})
            if (!is_live(index)) blocks.set(index, take(index.raw()));
    }
    void free_each(Blocks const& blocks) noexcept {
        for (BlockIndex const index : core::IndexRange<kBlocks>{}) {
            CRUCIBLE_TEST_ASSERT(test_ctx(), read(blocks.at(index)) == index.raw());
            RawHeap::release(::foundation::effects::testing::test(), heap_, class_of_test(), blocks.at(index));
        }
    }

    [[nodiscard]] static bool is_live(BlockIndex index) noexcept { return index.raw() % kBlocksForOneLive == 0; }

private:
    [[nodiscard]] alloc::AddressWord take(std::uint64_t word) noexcept {
        alloc::AddressWord const block =
            RawHeap::allocate(::foundation::effects::testing::test(), heap_, class_of_test());
        RawHeap::write_first_word(::foundation::effects::testing::test(), block, word);
        return block;
    }
    [[nodiscard]] static std::uint64_t read(alloc::AddressWord block) noexcept {
        return RawHeap::read_first_word(::foundation::effects::testing::test(), block);
    }

    alloc::HeapState& heap_;
};

[[nodiscard]] inline std::uint64_t offset_of(alloc::AddressWord block) noexcept {
    return static_cast<std::uint64_t>(block)
         - static_cast<std::uint64_t>(alloc::alloc_root_.window(alloc::kHostWindow).base());
}

// The offsets of the blocks from the base of the window, which the thread gives to the test.
class Offsets final {
public:
    void publish(Blocks const& blocks) noexcept {
        for (BlockIndex const index : core::IndexRange<kBlocks>{}) {
            std::uint64_t const offset = offset_of(blocks.at(index));
            offsets_.with_element(index, [offset](Offset& cell) noexcept { cell.store_release(offset); });
        }
    }
    [[nodiscard]] std::uint64_t at(BlockIndex index) const noexcept {
        return offsets_.with_element(index, [](Offset const& cell) noexcept { return cell.load_acquire(); });
    }

private:
    using Offset = core::Atomic<std::uint64_t>;
    core::FixedArray<Offset, kBlocks> offsets_{};
};

// The chunks from the lowest one of the blocks on, which hold each block of a thread.
inline constexpr std::size_t kMostChunks = 8;

[[nodiscard]] inline std::uint64_t first_chunk_of(Offsets const& offsets) noexcept {
    std::uint64_t first_chunk = ~std::uint64_t{0};
    for (BlockIndex const index : core::IndexRange<kBlocks>{})
        first_chunk = core::min(first_chunk, offsets.at(index) >> alloc::kChunkShift);
    return first_chunk;
}

// The pages with a frame among the ones of the blocks.
[[nodiscard]] inline std::size_t count_frames(Offsets const& offsets) noexcept {
    std::size_t frames = 0;
    std::uint64_t const first_chunk = first_chunk_of(offsets);
    for (std::uint64_t chunk = first_chunk; chunk < first_chunk + kMostChunks; ++chunk) {
        core::BitSet<alloc::kPagesPerChunk> used{};
        for (BlockIndex const index : core::IndexRange<kBlocks>{}) {
            std::uint64_t const offset = offsets.at(index);
            CRUCIBLE_TEST_ASSERT(test_ctx(), offset >> alloc::kChunkShift < first_chunk + kMostChunks);
            if (offset >> alloc::kChunkShift == chunk)
                used.set(core::Index<alloc::kPagesPerChunk>::mask(offset >> alloc::kPageShift));
        }
        if (used.is_empty()) continue;
        ChunkFrames const found{chunk};
        for (core::Index<alloc::kPagesPerChunk> const page : core::IndexRange<alloc::kPagesPerChunk>{})
            if (used.test(page) && found.has_frame(alloc::ChunkPageIndex::mask(page.raw()))) ++frames;
    }
    return frames;
}

// Lets the kernel take each offered page of the chunks of the blocks.
inline void take_offered_pages_of(Offsets const& offsets) noexcept {
    auto const base = static_cast<std::uint64_t>(alloc::alloc_root_.window(alloc::kHostWindow).base());
    std::uint64_t const first_chunk = first_chunk_of(offsets);
    for (std::uint64_t chunk = first_chunk; chunk < first_chunk + kMostChunks; ++chunk) {
        if (alloc::is_guard_chunk(alloc::ChunkIndex{core::wrapping_narrow<std::uint32_t>(chunk)})) continue;
        take_offered_pages(base + (chunk << alloc::kChunkShift), std::uint64_t{1} << alloc::kChunkShift);
    }
}

// The pages with a frame after a shortage, in which the kernel takes offered pages.
[[nodiscard]] inline std::size_t count_frames_in_a_shortage(Offsets const& offsets) noexcept {
    take_offered_pages_of(offsets);
    return count_frames(offsets);
}

// True when the frames after a shortage fit to so many offered pages.  Each page with no offer keeps its frame.  The
// kernel promises nothing for the other ones: it passes over an offer of a page that it holds at that moment, and it
// tells nobody (the offers of foundation/os/PageSource.h).  On a host that is short of memory, these are one or two of
// 1,000 pages.  So a test asks the purger for the exact count of its offers, and the frames show that the offers reach
// the kernel.
[[nodiscard]] constexpr bool fits_to_offers(std::size_t frames, std::size_t offered) noexcept {
    return frames >= kBlocks / 4 - offered && frames <= kBlocks / 4 - offered / 2;
}

// The pages that keep their bytes in a shortage: one for each live block and for each block of the bin.
[[nodiscard]] inline std::size_t most_kept_pages() noexcept {
    return kLiveBlocks + std::size_t{alloc::bin_capacity(class_of_test())};
}

}  // namespace crucible::test
