// The remote free of foundation/alloc/HeapState.h: the ambient free, the
// envelopes of the outbox, and the drain of the inbox of the owner.
//
//   - 63 threads free the blocks of one heap through the ambient free, while
//     the owner drains its inbox, and then the owner holds each block again:
//     no slot of the heap stays taken.
//   - The first call of a new thread is the free of a block of another heap:
//     it claims the heap of the thread through the sentinel and sends the
//     block home.
//   - A full envelope of the class of a refill fills the empty bin with no
//     bitmap work: the counter of the census rises by one, and the slots of
//     the slabs stay taken.
//   - Three envelopes of one class, two full and one part-full, wait for the
//     refills of their class, which take one after the other with no bitmap
//     work.  A refill of another class leaves the words of an envelope, and the
//     tick gives them home.
//   - The words of an envelope past half a bin go home at the refill, and an
//     envelope of a class past the last waiting class goes home at the sort.
//   - The words of an envelope depend on its class, and a full envelope posts
//     with no flush.  A class above 32 KiB posts each block at once.
//   - A slow path takes at most kSlowPathEnvelopes from its inbox, and the next one
//     goes on.
//   - A free stays in the outbox of its heap until flush_outbox, and then
//     the owner holds it.
//   - A thread that only frees the blocks of an owner gets its empty
//     envelopes back: over 64 rounds of 1024 blocks, the envelope table
//     claims no envelope after the eighth round.
//   - In a child process, a block that another thread frees two times dies
//     when the owner gives its envelope home, also when each of two waiting
//     envelopes holds the block one time.  In a build with ASan or TSan, the
//     refill of the class finds such a pair, and the tests of the words that go
//     into the bin with no bitmap work run in the other builds.
//   - In a child process, an address outside the window dies at the ambient
//     free, before any allocation can give it out.
//   - flush_thread_outbox posts each open envelope, and on a thread with no
//     heap it changes nothing.  The count of open envelopes agrees with the
//     keyed slots of the outbox in each census.
//   - A busy thread that never parks keeps its envelopes open until the
//     tick of its slow paths, and the tick posts each one.
//   - A tick gives half of an idle bin home.  An idle bin of large blocks goes home whole
//     after kIdleBinPeriod slow paths with no refill and no flush of its class.
//   - A tick gives many waiting envelopes home in slices of kDrainSlice.  A flip of the
//     purge epoch between two slices moves no turn of a slice.  A thread
//     that adopts a heap starts its first drain at the first class, also when the
//     drain of the ended thread had a rest.
//   - A bin whose class had no refill and no flush in a period loses the
//     older half of its blocks at the tick, and an active bin keeps them.
//   - A wait of an event count in each of its three forms, a park of a park
//     word and a park of a seat of a sleep roster post each open envelope
//     before they can park.
//   - The join of a thread and the wait for the report of a started thread post
//     each open envelope before they sleep.
//   - So do the waits that sleep by themselves: the two polls of a session, a take of
//     foundation/Locked.h and a call of fixy/handle/Once.h.

#include "../bounded_wait.h"
#include "test_purger.h"
#include "this_cpu.h"

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Envelope.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/Root.h>
#include <foundation/heap/RawHeap.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/AsymmetricFence.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/PairLatch.h>
#include <fixy/concurrent/ParkWord.h>
#include <fixy/concurrent/SleepRoster.h>
#include <fixy/handle/Once.h>
#include <fixy/os/Futex.h>
#include <fixy/os/SpinLock.h>
#include <fixy/os/StartReport.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <fixy/session/Watch.h>
#include <foundation/Locked.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/WakeWord.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;
using ::fixy::concurrent::operator""_us;

// The context of a thread that waits.
[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_bg() noexcept {
    return ::fixy::BgLoadCtx{::foundation::effects::testing::bg()};
}

// The allocation capability of the test, for each claim of a heap.
[[nodiscard]] ::foundation::core::Alloc grant_alloc() noexcept { return ::foundation::effects::testing::test().alloc; }

// The raw doors of the engine for the test (foundation/heap/RawHeap.h).
[[nodiscard]] alloc::AddressWord allocate_raw(alloc::HeapState& heap, alloc::SizeClass size_class) noexcept {
    return ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), heap, size_class);
}
void release_raw(alloc::HeapState& heap, alloc::SizeClass size_class, alloc::AddressWord block) noexcept {
    ::foundation::heap::RawHeap::release(::foundation::effects::testing::test(), heap, size_class, block);
}
void release_any_raw(alloc::HeapState& heap, alloc::SizeClass size_class, alloc::AddressWord block) noexcept {
    ::foundation::heap::RawHeap::release_any(::foundation::effects::testing::test(), heap, size_class, block);
}

// The freeing threads, the blocks of each one, and the classes of the blocks.
constexpr std::uint32_t kFreeingThreads = 63;
constexpr std::size_t kBlocksOfEachThread = 512;
constexpr std::size_t kBlocks = std::size_t{kFreeingThreads} * kBlocksOfEachThread;
constexpr std::uint32_t kClasses = 8;
// The drains of the owner while the threads free.
constexpr std::size_t kOwnerDrains = 2000;

using BlockIndex = core::Index<kBlocks>;

[[nodiscard]] alloc::SizeClass class_of(std::size_t value) noexcept {
    return alloc::SizeClass::check(::fixy::narrow<std::uint8_t>(value).expect("a class of the test lies below 256"))
        .expect("a class of the test lies in 1 to 64");
}

// The class of the block at the position: the classes 1 to kClasses in turn.
[[nodiscard]] alloc::SizeClass class_at(std::size_t position) noexcept { return class_of(1 + position % kClasses); }

// The blocks that a test takes from the owner heap.  A test keeps them in a
// Box, whose storage can come from that heap, and the census would count it.
// So the notes are larger than each slot, and their storage is a span of its
// own.
struct Blocks {
    core::FixedArray<alloc::AddressWord, kBlocks> words{};
    core::FixedArray<std::uint8_t, alloc::kLargestSlotBytes> more_than_a_slot{};
};

[[nodiscard]] BlockIndex block_at(std::size_t raw) noexcept {
    return BlockIndex::check(raw).expect("a block of the test lies below kBlocks");
}

// The value of body, which runs on a second thread with the options that the call joins.
template <class Body>
[[nodiscard]] auto on_thread_with(::fixy::thread::ThreadOptions const& options, Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values =
        ::fixy::thread::run_joined(bg, options, std::move(body)).expect("the host starts the thread of the test");
    return values.at(::fixy::index<0>());
}

// The value of body, which runs on a second thread that the call joins.
template <class Body>
[[nodiscard]] auto on_other_thread(Body body) {
    return on_thread_with(::fixy::thread::ThreadOptions{}, std::move(body));
}

// Takes count blocks of the class from the heap into the first words of
// BLOCKS, then gives the other blocks of the bins back to their slabs, so
// each bin is empty and only the blocks of the test are taken.
void take_blocks(alloc::HeapState& heap, alloc::SizeClass size_class, std::size_t count, Blocks& blocks) noexcept {
    for (std::size_t position = 0; position < count; ++position) {
        blocks.words.set(block_at(position), allocate_raw(heap, size_class));
    }
    heap.flush_bins();
}

// True when no slot of the heap is taken after a drain and a flush of the
// bins, so the heap holds each block of the test again.
[[nodiscard]] bool holds_each_block(alloc::HeapState& heap) noexcept {
    heap.flush_bins();
    alloc::HeapCensus const census = heap.census();
    return census.taken_slots().raw() == 0 && census.binned_blocks().raw() == 0
        && census.slabs_with_wrong_bitmap().raw() == 0 && census.empty_slabs().raw() == census.slabs().raw();
}

// The indexes of the freeing threads, from 0 to Count - 1, as one pack.
// __integer_pack of GCC gives the pack, as in foundation/Simd.h.
template <std::uint32_t... Indexes>
struct ThreadList {};
template <std::uint32_t Count>
using thread_list_t = ThreadList<__integer_pack(Count)...>;

// The body of the freeing thread Index: it frees the blocks Index,
// Index + 63, Index + 126 and the rest of its stride through the ambient
// free, then posts its open envelopes.
template <std::uint32_t Index>
[[nodiscard]] auto freeing_body(Blocks& blocks) noexcept {
    return [&blocks] noexcept {
        for (std::size_t position = Index; position < kBlocks; position += kFreeingThreads) {
            release_any_raw(alloc::current_heap(), class_at(position), blocks.words.at(block_at(position)));
        }
        alloc::claim_thread_heap(grant_alloc()).flush_outbox();
    };
}

// Runs the 63 freeing threads and the owner, which drains its inbox at the
// same time.
template <std::uint32_t... Indexes>
void free_on_each_thread(Blocks& blocks, alloc::HeapState& heap, ThreadList<Indexes...> /*threads*/) noexcept {
    auto drain = [&heap] noexcept {
        for (std::size_t round = 0; round < kOwnerDrains; ++round) {
            heap.flush_bins();
        }
    };
    ::fixy::thread::run_joined_raw_probe(
        ::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, TestRunnerCtx{::foundation::effects::testing::test()},
        "the blocks and the owner heap under test are the state of the run", ::fixy::thread::ThreadOptions{},
        freeing_body<Indexes>(blocks)..., std::move(drain))
        .expect("the thread door starts the freeing threads and the owner");
}

void sixty_three_threads_free_into_one_heap(TestRunnerCtx const& test) {
    bool const is_home = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_sound, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            for (std::size_t position = 0; position < kBlocks; ++position) {
                blocks.words.set(block_at(position), allocate_raw(heap, class_at(position)));
            }
            bool const were_taken = heap.census().taken_slots().raw() >= kBlocks;
            free_on_each_thread(blocks, heap, thread_list_t<kFreeingThreads>{});
            return were_taken && holds_each_block(heap);
        });
        return is_sound;
    });
    CRUCIBLE_TEST_ASSERT(test, is_home);
    pass(test, "  sixty_three_threads_free_into_one_heap: PASSED\n");
}

void first_free_of_a_foreign_block_claims_a_heap(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
        alloc::AddressWord const block = allocate_raw(heap, class_of(4));
        heap.flush_bins();
        bool const was_taken = heap.census().taken_slots().raw() == 1;
        bool const is_claimed = on_other_thread([block] noexcept {
            bool const was_sentinel = alloc::is_sentinel(alloc::current_heap());
            release_any_raw(alloc::current_heap(), class_of(4), block);
            alloc::HeapState& freeing = alloc::current_heap();
            bool const has_heap = !alloc::is_sentinel(freeing) && freeing.census().taken_slots().raw() == 0;
            freeing.flush_outbox();
            return was_sentinel && has_heap;
        });
        return was_taken && is_claimed && holds_each_block(heap);
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  first_free_of_a_foreign_block_claims_a_heap: PASSED\n");
}

// The class of the tests of one envelope.  Its bin holds 128 words, so a
// refill fills 64, and one envelope of 61 words fits.
constexpr std::uint32_t kEnvelopeClass = 5;

void envelope_fills_the_bin_with_no_bitmap_work(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, alloc::bin_capacity(class_of(kEnvelopeClass)) / 2 >= alloc::kEnvelopeBlocks.raw());
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_filled, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            alloc::SizeClass const size_class = class_of(kEnvelopeClass);
            take_blocks(heap, size_class, alloc::kEnvelopeBlocks.raw(), blocks);
            bool const is_freed = on_other_thread([&blocks, size_class] noexcept {
                for (std::size_t position = 0; position < alloc::kEnvelopeBlocks.raw(); ++position) {
                    release_any_raw(alloc::current_heap(), size_class, blocks.words.at(block_at(position)));
                }
                alloc::current_heap().flush_outbox();
                return !alloc::is_sentinel(alloc::current_heap());
            });
            std::size_t const refills_before = heap.census().envelope_refills().raw();
            alloc::AddressWord const first = allocate_raw(heap, size_class);
            alloc::HeapCensus const census = heap.census();
            bool is_one_of_them = false;
            for (std::size_t position = 0; position < alloc::kEnvelopeBlocks.raw(); ++position) {
                is_one_of_them = is_one_of_them || blocks.words.at(block_at(position)) == first;
            }
            // The slots of the kEnvelopeBlocks blocks stay taken: one block is
            // out of the bin and the others are in it, so the refill wrote no
            // bitmap.
            bool const is_from_envelope = census.envelope_refills().raw() == refills_before + 1
                                       && census.taken_slots().raw() == alloc::kEnvelopeBlocks.raw()
                                       && census.binned_blocks().raw() == alloc::kEnvelopeBlocks.raw() - 1U;
            release_raw(heap, size_class, first);
            return is_freed && is_one_of_them && is_from_envelope && holds_each_block(heap);
        });
        return is_filled;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  envelope_fills_the_bin_with_no_bitmap_work: PASSED\n");
}

// The words of a full envelope and of a part of one, and the words of two full
// envelopes and one part.  A heap that took its kFreeClaims envelopes posts no
// envelope with fewer than kFewWords words.  The freeing thread can adopt such a heap
// from an earlier test: on one CPU, the 63 freeing threads run one after the other in
// one heap.  So the part has kFewWords words, and each heap posts it.
constexpr std::size_t kFullWords = alloc::kEnvelopeBlocks.raw();
constexpr std::size_t kPartWords = alloc::kFewWords.raw();
constexpr std::size_t kThreeEnvelopes = 2 * kFullWords + kPartWords;

// The refills that the census counts for one refill of a class with a waiting
// envelope: none in a build whose words pass the bitmap.
constexpr std::size_t kEnvelopeRefill = alloc::kWordsPassTheBitmap ? 0 : 1;

// Takes count blocks of the class from the heap, and frees them on a second
// thread, which posts its envelopes.  True when that thread claimed a heap.
[[nodiscard]] bool free_from_other_heap(alloc::HeapState& heap, alloc::SizeClass size_class, std::size_t count,
                                        Blocks& blocks) noexcept {
    take_blocks(heap, size_class, count, blocks);
    return on_other_thread([&blocks, size_class, count] noexcept {
        for (std::size_t position = 0; position < count; ++position) {
            release_any_raw(alloc::current_heap(), size_class, blocks.words.at(block_at(position)));
        }
        alloc::current_heap().flush_outbox();
        return !alloc::is_sentinel(alloc::current_heap());
    });
}

// True for a heap whose census counts the taken slots, the words of the waiting
// envelopes and the refills from envelopes.
[[nodiscard]] bool has_counts(alloc::HeapState const& heap, std::size_t taken, std::size_t waiting,
                              std::size_t refills) noexcept {
    alloc::HeapCensus const census = heap.census();
    return census.taken_slots().raw() == taken && census.waiting_blocks().raw() == waiting
        && census.envelope_refills().raw() == refills;
}

// The refills of the class take one envelope after the other: the first one of
// the inbox, then the last one that came to the list, then the other one.  No
// refill writes a bitmap: the slots of the three envelopes stay taken to the
// end.
void waiting_envelopes_fill_the_bin_one_at_a_time(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_whole, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            alloc::SizeClass const size_class = class_of(kEnvelopeClass);
            bool is_right = free_from_other_heap(heap, size_class, kThreeEnvelopes, blocks);
            std::size_t const refills = heap.census().envelope_refills().raw();
            std::size_t waiting = kThreeEnvelopes;
            for (std::size_t position = 0; position < kThreeEnvelopes; ++position) {
                blocks.words.set(block_at(position), allocate_raw(heap, size_class));
                std::size_t taken_envelopes = 1;
                waiting = kFullWords + kPartWords;
                if (position >= kFullWords) {
                    ++taken_envelopes;
                    waiting -= kPartWords;
                }
                if (position >= kFullWords + kPartWords) {
                    ++taken_envelopes;
                    waiting -= kFullWords;
                }
                is_right = is_right && has_counts(heap, kThreeEnvelopes, waiting, refills + taken_envelopes);
            }
            for (std::size_t position = 0; position < kThreeEnvelopes; ++position) {
                release_raw(heap, size_class, blocks.words.at(block_at(position)));
            }
            return is_right && waiting == 0 && holds_each_block(heap);
        });
        return is_whole;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  waiting_envelopes_fill_the_bin_one_at_a_time: PASSED\n");
}

// A refill of another class puts the envelope into the list of its class and
// reads no word of it: its slots stay taken.  Then a refill of the class takes
// the envelope.  In a build whose words pass the bitmap, the words go home
// first, and the refill takes half a bin from the slabs.
void refill_of_another_class_leaves_the_words(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_left, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            alloc::SizeClass const size_class = class_of(kEnvelopeClass);
            alloc::SizeClass const other = class_of(kEnvelopeClass + 1);
            std::size_t const refill = alloc::bin_capacity(other) / 2;
            bool const is_freed = free_from_other_heap(heap, size_class, kFullWords, blocks);
            std::size_t const refills = heap.census().envelope_refills().raw();
            alloc::AddressWord const beside = allocate_raw(heap, other);
            bool const is_waiting = has_counts(heap, kFullWords + refill, kFullWords, refills);
            alloc::AddressWord const block = allocate_raw(heap, size_class);
            std::size_t const own = alloc::kWordsPassTheBitmap ? alloc::bin_capacity(size_class) / 2 : kFullWords;
            bool const is_taken = has_counts(heap, own + refill, 0, refills + kEnvelopeRefill);
            release_raw(heap, other, beside);
            release_raw(heap, size_class, block);
            return is_freed && is_waiting && is_taken && holds_each_block(heap);
        });
        return is_left;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  refill_of_another_class_leaves_the_words: PASSED\n");
}

// The last waiting class, whose half bin holds fewer words than an envelope,
// gives the other words home at its refill.  An envelope of the next class goes
// home at the first sort.
void words_past_half_a_bin_go_home(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_home, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            alloc::SizeClass const last = class_of(alloc::kLastWaitingClass);
            std::size_t const half = alloc::bin_capacity(last) / 2;
            std::size_t const full_words = alloc::envelope_words_of(last).raw();
            bool is_right = half < full_words && free_from_other_heap(heap, last, full_words, blocks);
            std::size_t const refills = heap.census().envelope_refills().raw();
            alloc::AddressWord const block = allocate_raw(heap, last);
            is_right = is_right && has_counts(heap, half, 0, refills + kEnvelopeRefill);
            release_raw(heap, last, block);
            heap.flush_bins();
            alloc::SizeClass const larger = class_of(alloc::kLastWaitingClass + 1U);
            is_right = is_right && free_from_other_heap(heap, larger, alloc::envelope_words_of(larger).raw(), blocks);
            alloc::AddressWord const beside = allocate_raw(heap, last);
            is_right = is_right && has_counts(heap, half, 0, refills + kEnvelopeRefill);
            release_raw(heap, last, beside);
            return is_right && holds_each_block(heap);
        });
        return is_home;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  words_past_half_a_bin_go_home: PASSED\n");
}

// The frees of one class post an envelope each time that its words are full: the
// next free opens a fresh one.  So the owner sees each full envelope with no
// flush of the outbox, and the last words stay with the freeing heap.  A class
// above 32 KiB keeps none.
void full_envelopes_of_a_class_post_with_no_flush(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_posted, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            bool is_right = true;
            constexpr core::FixedArray<std::uint32_t, 9> kFreedClasses{5U, 12U, 13U, 16U, 20U, 24U, 32U, 33U, 52U};
            for (std::uint32_t const value : kFreedClasses) {
                alloc::SizeClass const size_class = class_of(value);
                std::size_t const words = alloc::envelope_words_of(size_class).raw();
                std::size_t const frees = 2 * words;
                take_blocks(heap, size_class, frees, blocks);
                std::size_t kept = kBlocks;
                auto freeing = [&heap, &blocks, &kept, size_class, frees] noexcept {
                    for (std::size_t position = 0; position < frees; ++position) {
                        release_any_raw(alloc::current_heap(), size_class, blocks.words.at(block_at(position)));
                    }
                    heap.flush_bins();
                    kept = heap.census().taken_slots().raw();
                };
                ::fixy::thread::run_joined_raw_probe(
                    ::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                    TestRunnerCtx{::foundation::effects::testing::test()},
                    "the owner waits in the join, so the freeing thread reads and changes its heap alone",
                    ::fixy::thread::ThreadOptions{}, std::move(freeing))
                    .expect("the thread door starts the freeing thread");
                is_right = is_right && kept == (words == 1 ? 0 : words) && holds_each_block(heap);
            }
            return is_right;
        });
        return is_posted;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  full_envelopes_of_a_class_post_with_no_flush: PASSED\n");
}

// The class of the test of the budget of a drain, the envelopes that it posts, and the
// blocks that fill them.  An envelope of this class goes home at its sort, because the
// class waits for no refill.  So the taken slots show how many envelopes a slow path took.
constexpr alloc::SizeClass kHomeClass = alloc::SizeClass::constant<24>();
constexpr std::size_t kWordsOfHomeClass = alloc::envelope_words_of(kHomeClass).raw();
constexpr std::size_t kPostedEnvelopes = 3 * alloc::kSlowPathEnvelopes.raw();
constexpr std::size_t kPostedBlocks = kPostedEnvelopes * kWordsOfHomeClass;
static_assert(kPostedBlocks <= kBlocks && !alloc::is_waiting_class(kHomeClass));

void slow_path_takes_some_envelopes(TestRunnerCtx const& test) {
    bool const is_bounded = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_taken_in_steps, scratch] =
            core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                take_blocks(heap, kHomeClass, kPostedBlocks, blocks);
                std::size_t left = heap.census().taken_slots().raw();
                bool const is_freed = on_other_thread([&blocks] noexcept {
                    for (std::size_t position = 0; position < kPostedBlocks; ++position)
                        release_any_raw(alloc::current_heap(), kHomeClass, blocks.words.at(block_at(position)));
                    alloc::current_heap().flush_outbox();
                    return true;
                });
                // The first take of a class is one slow path: the refill of an empty bin.
                for (std::size_t slow_path = 0; slow_path < 3; ++slow_path) {
                    alloc::SizeClass const other = class_of(30 + slow_path);
                    release_raw(heap, other, allocate_raw(heap, other));
                    alloc::HeapCensus const census = heap.census();
                    std::size_t const now = census.taken_slots().raw() - census.binned_blocks().raw();
                    if (left - now != alloc::kSlowPathEnvelopes.raw() * kWordsOfHomeClass) return false;
                    left = now;
                }
                return is_freed && holds_each_block(heap);
            });
        return is_taken_in_steps;
    });
    CRUCIBLE_TEST_ASSERT(test, is_bounded);
    pass(test, "  slow_path_takes_some_envelopes: PASSED\n");
}

// The steps of the test of the outbox, which the two threads take in turn.
enum class OutboxStep : std::uint32_t {
    start,
    freed,
    counted,
    posted,
};

void flush_outbox_posts_each_open_envelope(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_posted, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            constexpr std::size_t kFreed = 10;
            for (std::size_t position = 0; position < kFreed; ++position) {
                blocks.words.set(block_at(position), allocate_raw(heap, class_at(position)));
            }
            heap.flush_bins();
            core::Atomic<OutboxStep> step{OutboxStep::start};
            bool is_kept = false;
            auto freeing = [&blocks, &step]() noexcept {
                for (std::size_t position = 0; position < kFreed; ++position) {
                    release_any_raw(alloc::current_heap(), class_at(position), blocks.words.at(block_at(position)));
                }
                step.store_release(OutboxStep::freed);
                while (step.load_acquire() != OutboxStep::counted) {
                    CRUCIBLE_SPIN_PAUSE;
                }
                alloc::current_heap().flush_outbox();
                step.store_release(OutboxStep::posted);
            };
            auto owner = [&heap, &step, &is_kept]() noexcept {
                while (step.load_acquire() != OutboxStep::freed) {
                    CRUCIBLE_SPIN_PAUSE;
                }
                heap.flush_bins();
                is_kept = heap.census().taken_slots().raw() == kFreed;
                step.store_release(OutboxStep::counted);
                while (step.load_acquire() != OutboxStep::posted) {
                    CRUCIBLE_SPIN_PAUSE;
                }
            };
            ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                                 TestRunnerCtx{::foundation::effects::testing::test()},
                                                 "the heap and the step under test are the state of the run",
                                                 ::fixy::thread::ThreadOptions{}, std::move(freeing), std::move(owner))
                .expect("the thread door starts the freeing thread and the owner");
            return is_kept && holds_each_block(heap);
        });
        return is_posted;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  flush_outbox_posts_each_open_envelope: PASSED\n");
}

// The rounds of the test of the return, the round of its first count, and
// the blocks of each round.
constexpr std::size_t kReturnRounds = 64;
constexpr std::size_t kFirstCountedRound = 8;
constexpr std::size_t kRoundBlocks = 1024;

// The thread whose turn it is in the test of the return.
enum class ReturnTurn : std::uint32_t {
    owner,
    freeing,
};

void one_way_frees_reuse_their_envelopes(TestRunnerCtx const& test) {
    bool const is_bounded = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_reused, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            core::Atomic<ReturnTurn> turn{ReturnTurn::owner};
            std::uint32_t claimed_first = 0;
            std::uint32_t claimed_last = 0;
            auto owner = [&blocks, &turn, &claimed_first, &claimed_last]() noexcept {
                alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
                for (std::size_t round = 0; round < kReturnRounds; ++round) {
                    while (turn.load_acquire() != ReturnTurn::owner) {
                        CRUCIBLE_SPIN_PAUSE;
                    }
                    if (round == kFirstCountedRound) claimed_first = alloc::alloc_root_.claimed_envelopes();
                    for (std::size_t position = 0; position < kRoundBlocks; ++position) {
                        blocks.words.set(block_at(position), allocate_raw(heap, class_of(1)));
                    }
                    turn.store_release(ReturnTurn::freeing);
                }
                while (turn.load_acquire() != ReturnTurn::owner) {
                    CRUCIBLE_SPIN_PAUSE;
                }
                claimed_last = alloc::alloc_root_.claimed_envelopes();
                heap.flush_bins();
            };
            auto freeing = [&blocks, &turn]() noexcept {
                for (std::size_t round = 0; round < kReturnRounds; ++round) {
                    while (turn.load_acquire() != ReturnTurn::freeing) {
                        CRUCIBLE_SPIN_PAUSE;
                    }
                    for (std::size_t position = 0; position < kRoundBlocks; ++position) {
                        release_any_raw(alloc::current_heap(), class_of(1), blocks.words.at(block_at(position)));
                    }
                    alloc::current_heap().flush_outbox();
                    turn.store_release(ReturnTurn::owner);
                }
            };
            ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                                 TestRunnerCtx{::foundation::effects::testing::test()},
                                                 "the blocks and the turn under test are the state of the run",
                                                 ::fixy::thread::ThreadOptions{}, std::move(owner), std::move(freeing))
                .expect("the thread door starts the owner and the freeing thread");
            return claimed_first != 0 && claimed_last == claimed_first;
        });
        return is_reused;
    });
    CRUCIBLE_TEST_ASSERT(test, is_bounded);
    pass(test, "  one_way_frees_reuse_their_envelopes: PASSED\n");
}

void second_remote_free_dies_at_the_drain(TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            alloc::AddressWord const block = allocate_raw(heap, class_of(2));
            static_cast<void>(allocate_raw(heap, class_of(2)));
            heap.flush_bins();
            bool const is_freed = on_other_thread([block] noexcept {
                release_any_raw(alloc::current_heap(), class_of(2), block);
                release_any_raw(alloc::current_heap(), class_of(2), block);
                alloc::current_heap().flush_outbox();
                return !alloc::is_sentinel(alloc::current_heap());
            });
            if (is_freed) heap.flush_bins();
        },
        "a double free");
    pass(test, "  second_remote_free_dies_at_the_drain: PASSED\n");
}

// Puts two envelopes with one block of the class 2 into the list of the class:
// each of two threads posts one with the block, and a refill of another class
// sorts both.  True when both envelopes wait.
[[nodiscard]] bool make_two_envelopes_of_one_block(alloc::HeapState& heap) noexcept {
    alloc::AddressWord const block = allocate_raw(heap, class_of(2));
    static_cast<void>(allocate_raw(heap, class_of(2)));
    heap.flush_bins();
    for (std::uint32_t thread = 0; thread < 2; ++thread) {
        static_cast<void>(on_other_thread([block] noexcept {
            release_any_raw(alloc::current_heap(), class_of(2), block);
            alloc::current_heap().flush_outbox();
            return true;
        }));
    }
    static_cast<void>(allocate_raw(heap, class_of(3)));
    return heap.census().waiting_blocks().raw() == 2;
}

void second_remote_free_dies_when_its_envelope_goes_home(TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            if (make_two_envelopes_of_one_block(heap)) heap.flush_bins();
        },
        "a double free");
    pass(test, "  second_remote_free_dies_when_its_envelope_goes_home: PASSED\n");
}

// In a build whose words pass the bitmap, the refill of the class gives both
// envelopes home before it takes a block.
void second_remote_free_dies_at_the_refill(TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            if (make_two_envelopes_of_one_block(heap)) static_cast<void>(allocate_raw(heap, class_of(2)));
        },
        "a double free");
    pass(test, "  second_remote_free_dies_at_the_refill: PASSED\n");
}

// The context of a thread that may park on a futex.
using ParkCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Bg,
    ::foundation::effects::Row<::foundation::effects::Effect::Bg, ::foundation::effects::Effect::Alloc,
                               ::foundation::effects::Effect::IO, ::foundation::effects::Effect::Block,
                               ::foundation::effects::Effect::Nondet>>;

// The blocks of the tests of the flush: fewer than one envelope of each of
// kClasses classes, so each envelope stays open until a flush.
constexpr std::size_t kOpenBlocks = 24;

// The open envelopes of the heap of the calling thread, from its census.
[[nodiscard]] std::size_t open_envelopes_of_thread() noexcept {
    alloc::HeapCensus const census = alloc::current_heap().census();
    CRUCIBLE_FATAL_INVARIANT(census.open_envelopes().raw() == census.keyed_slots().raw());
    return census.open_envelopes().raw();
}

// Frees the first kOpenBlocks blocks through the ambient free of the calling
// thread, which opens envelopes and posts none.
void free_open(Blocks& blocks) noexcept {
    for (std::size_t position = 0; position < kOpenBlocks; ++position) {
        release_any_raw(alloc::current_heap(), class_at(position), blocks.words.at(block_at(position)));
    }
}

// flush_thread_outbox posts each open envelope of the calling thread, so its
// count of open envelopes falls to zero and the owner holds each block.  On a
// thread with no heap, the flush reads one word and changes nothing.
void flush_thread_outbox_posts_each_open_envelope(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_posted, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            for (std::size_t position = 0; position < kOpenBlocks; ++position) {
                blocks.words.set(block_at(position), allocate_raw(heap, class_at(position)));
            }
            heap.flush_bins();
            bool const is_counted = on_other_thread([&blocks] noexcept {
                alloc::OutboxFlushed const first = alloc::flush_thread_outbox(grant_alloc());
                static_cast<void>(first);
                bool const was_quiet = alloc::is_sentinel(alloc::current_heap());
                free_open(blocks);
                bool const was_open = open_envelopes_of_thread() == kClasses;
                alloc::OutboxFlushed const flushed = alloc::flush_thread_outbox(grant_alloc());
                static_cast<void>(flushed);
                return was_quiet && was_open && open_envelopes_of_thread() == 0;
            });
            return is_counted && holds_each_block(heap);
        });
        return is_posted;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  flush_thread_outbox_posts_each_open_envelope: PASSED\n");
}

// The class of the blocks that step the ticks of a heap, and the blocks that
// a step holds at most, in the words of Blocks from kOpenBlocks on.  A take
// that finds the bin empty is a refill, and a give-back that finds it full is
// a flush: each one slow path.
constexpr std::uint32_t kTickClass = 12;
constexpr std::size_t kStepBlocks = 512;

// The blocks that the steps hold, and whether the steps take or give back.
struct TickSteps {
    std::size_t held = 0;
    bool is_taking = true;
};

// One step: takes kStepBlocks blocks of kTickClass one at a time, then gives
// them back one at a time, so the bin of the class empties and fills in turn.
void step_once(alloc::HeapState& heap, Blocks& blocks, TickSteps& steps) noexcept {
    if (steps.is_taking) {
        blocks.words.set(block_at(kOpenBlocks + steps.held), allocate_raw(heap, class_of(kTickClass)));
        ++steps.held;
        steps.is_taking = steps.held != kStepBlocks;
        return;
    }
    --steps.held;
    release_raw(heap, class_of(kTickClass), blocks.words.at(block_at(kOpenBlocks + steps.held)));
    steps.is_taking = steps.held == 0;
}

// Steps until the count of the ticks of the heap is at the phase, modulo
// kHeapTickPeriod.  Complexity: O(kStepBlocks) for each slow path.
void step_until_phase(alloc::HeapState& heap, Blocks& blocks, TickSteps& steps, std::uint64_t phase) noexcept {
    while (heap.ticks().word() % alloc::kHeapTickPeriod != phase) {
        step_once(heap, blocks, steps);
    }
}

// Gives each block that the steps hold back, and each block of the bins back
// to its slab, so a later adopter of the heap finds no taken slot.
void end_steps(alloc::HeapState& heap, Blocks& blocks, TickSteps& steps) noexcept {
    while (steps.held != 0) {
        --steps.held;
        release_raw(heap, class_of(kTickClass), blocks.words.at(block_at(kOpenBlocks + steps.held)));
    }
    heap.flush_bins();
}

// A busy thread that never parks and never flushes posts its open envelopes at
// a tick of its slow paths.  The inner thread steps its ticks to the phase 1,
// opens kClasses envelopes with the frees of the blocks of the outer heap, and
// steps until one slow path before the tick: each envelope is still open.  The
// next slow path is the tick, and no envelope is open after it.  The steps
// give each block back, so a later adopter of the heap finds no taken slot.
void tick_posts_the_open_envelopes(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_posted, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            for (std::size_t position = 0; position < kOpenBlocks; ++position) {
                blocks.words.set(block_at(position), allocate_raw(heap, class_at(position)));
            }
            heap.flush_bins();
            bool const is_ticked = on_other_thread([&blocks] noexcept {
                alloc::HeapState& own = alloc::claim_thread_heap(grant_alloc());
                TickSteps steps{};
                step_until_phase(own, blocks, steps, 1);
                free_open(blocks);
                step_until_phase(own, blocks, steps, alloc::kHeapTickPeriod - 1);
                bool const was_open = open_envelopes_of_thread() == kClasses;
                step_until_phase(own, blocks, steps, 0);
                bool const is_posted_at_tick = open_envelopes_of_thread() == 0;
                end_steps(own, blocks, steps);
                return was_open && is_posted_at_tick;
            });
            return is_ticked && holds_each_block(heap);
        });
        return is_posted;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  tick_posts_the_open_envelopes: PASSED\n");
}

// An envelope waits for a refill of its class until the tick, which gives its
// words home.  The steps refill another class and never this one.
void tick_gives_the_waiting_envelopes_home(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_given, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            alloc::HeapState& own = alloc::claim_thread_heap(grant_alloc());
            TickSteps steps{};
            step_until_phase(own, blocks, steps, 1);
            while (steps.held != 0) {
                step_once(own, blocks, steps);
            }
            bool const is_freed = free_from_other_heap(own, class_of(kEnvelopeClass), kFullWords, blocks);
            step_until_phase(own, blocks, steps, alloc::kHeapTickPeriod - 1);
            bool const was_waiting = own.census().waiting_blocks().raw() == kFullWords;
            step_until_phase(own, blocks, steps, 0);
            bool const is_home = own.census().waiting_blocks().raw() == 0;
            end_steps(own, blocks, steps);
            return is_freed && was_waiting && is_home && holds_each_block(own);
        });
        return is_given;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  tick_gives_the_waiting_envelopes_home: PASSED\n");
}

// The envelopes of two classes that wait at a tick: one and a half slices of a drain of
// the first class, and one slice of the second one.
constexpr std::uint32_t kSecondEnvelopeClass = 7;
constexpr std::size_t kSliceWords = std::size_t{alloc::kDrainSlice.raw()} * kFullWords;
static_assert(kSliceWords * 5 / 2 <= kBlocks);

// The flips of the purge epoch in the test below.
enum class DrainFlips : std::uint8_t {
    none,
    between_slices
};

// Many envelopes wait at a tick.  The tick gives one slice of them home, and each next
// slice comes kDrainSliceGap slow paths later.  No other slow path gives one home.  A flip
// and the end of a task between two slices start a page step, and the turns of the slices
// stay the same.
void tick_drains_many_envelopes_in_slices(TestRunnerCtx const& test, DrainFlips flips) {
    bool const is_sound = on_other_thread([flips] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_sliced, scratch] = core::with_mut(std::move(held), [flips](Blocks& blocks) noexcept {
            alloc::HeapState& own = alloc::claim_thread_heap(grant_alloc());
            TickSteps steps{};
            step_until_phase(own, blocks, steps, 1);
            while (steps.held != 0) {
                step_once(own, blocks, steps);
            }
            // The thread takes the blocks of both classes before the second thread frees
            // one, because a flush of the bins gives each waiting envelope home.
            auto const class_at = [](std::size_t position) noexcept {
                return class_of(position < kSliceWords * 3 / 2 ? kEnvelopeClass : kSecondEnvelopeClass);
            };
            for (std::size_t position = 0; position < kSliceWords * 5 / 2; ++position)
                blocks.words.set(block_at(position), allocate_raw(own, class_at(position)));
            own.flush_bins();
            bool const is_freed = on_other_thread([&blocks, class_at] noexcept {
                for (std::size_t position = 0; position < kSliceWords * 5 / 2; ++position)
                    release_any_raw(alloc::current_heap(), class_at(position), blocks.words.at(block_at(position)));
                alloc::current_heap().flush_outbox();
                return true;
            });
            auto const waits_with = [&own, &blocks, &steps](std::uint64_t phase, std::size_t words) noexcept {
                step_until_phase(own, blocks, steps, phase);
                return own.census().waiting_blocks().raw() == words;
            };
            // The words that wait five slow paths into a gap, with the flip there.
            auto const waits_over_a_flip_with = [&waits_with, flips](std::uint64_t gap_start,
                                                                     std::size_t words) noexcept {
                bool const is_right = waits_with(gap_start + 5, words);
                if (flips == DrainFlips::between_slices) {
                    TestPurger::flip();
                    static_cast<void>(alloc::flush_thread_outbox(grant_alloc()));
                }
                return is_right;
            };
            bool const is_sliced_home = waits_with(alloc::kHeapTickPeriod - 1, kSliceWords * 5 / 2)
                                     && waits_over_a_flip_with(0, kSliceWords * 3 / 2)
                                     && waits_with(alloc::kDrainSliceGap - 1, kSliceWords * 3 / 2)
                                     && waits_with(alloc::kDrainSliceGap, kSliceWords / 2)
                                     && waits_over_a_flip_with(alloc::kDrainSliceGap, kSliceWords / 2)
                                     && waits_with(2 * alloc::kDrainSliceGap - 1, kSliceWords / 2)
                                     && waits_with(2 * alloc::kDrainSliceGap, 0);
            end_steps(own, blocks, steps);
            return is_freed && is_sliced_home && holds_each_block(own);
        });
        return is_sliced;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    if (flips == DrainFlips::none) {
        pass(test, "  tick_drains_many_envelopes_in_slices: PASSED\n");
    } else {
        pass(test, "  flip_moves_no_slice_of_a_drain: PASSED\n");
    }
}

// The blocks of a class that wait in the heap of a thread one slow path before its first
// tick and at that tick.
struct FirstTick {
    alloc::ChunkOwner owner = alloc::ChunkOwner::none;
    std::size_t before = 0;
    std::size_t after = 0;
};

// Claims the heap of the thread, lets a second thread free count blocks of the class, and
// steps over the first tick.  The steps end with each block of theirs free and no flush
// of all bins, so a drain that has a rest keeps it to the end of the thread.
[[nodiscard]] FirstTick step_over_first_tick(alloc::SizeClass size_class, std::size_t count, Blocks& blocks) noexcept {
    alloc::HeapState& own = alloc::claim_thread_heap(grant_alloc());
    TickSteps steps{};
    bool const is_freed = free_from_other_heap(own, size_class, count, blocks);
    step_until_phase(own, blocks, steps, alloc::kHeapTickPeriod - 1);
    FirstTick seen{.owner = is_freed ? own.self() : alloc::ChunkOwner::none,
                   .before = own.census().waiting_blocks().raw()};
    step_until_phase(own, blocks, steps, 0);
    seen.after = own.census().waiting_blocks().raw();
    while (steps.held != 0) {
        --steps.held;
        release_raw(own, class_of(kTickClass), blocks.words.at(block_at(kOpenBlocks + steps.held)));
    }
    return seen;
}

// A thread ends while the drain of its tick has a rest.  The next thread adopts the heap,
// and its first tick starts a drain of its own at the first class.  With the rest of the
// ended thread, that drain would start past the class of the envelope that waits, and the
// turn of its slices would depend on the calls of the ended thread.
void adopted_heap_starts_a_drain_of_its_own(TestRunnerCtx const& test) {
    ::fixy::thread::ThreadOptions const one_cpu = options_on_this_cpu();
    core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
    [[maybe_unused]] auto [is_sound, scratch] = core::with_mut(std::move(held), [&one_cpu](Blocks& blocks) noexcept {
        FirstTick const ended = on_thread_with(one_cpu, [&blocks] noexcept {
            return step_over_first_tick(class_of(kSecondEnvelopeClass), kSliceWords * 3 / 2, blocks);
        });
        FirstTick const next = on_thread_with(
            one_cpu, [&blocks] noexcept { return step_over_first_tick(class_of(kEnvelopeClass), kFullWords, blocks); });
        return ended.owner != alloc::ChunkOwner::none && ended.owner == next.owner
            && ended.before == kSliceWords * 3 / 2 && ended.after == kSliceWords / 2 && next.before == kFullWords
            && next.after == 0;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  adopted_heap_starts_a_drain_of_its_own: PASSED\n");
}

// The class of the bin that turns idle in the test of the idle bins.
constexpr std::uint32_t kIdleClass = 20;

// A bin whose class had a refill in the period of a tick keeps its blocks at
// that tick.  In the next period the class has no refill and no flush, and
// its tick gives the older half of the bin back to its slabs.
void tick_halves_an_idle_bin(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_halved, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            alloc::HeapState& own = alloc::claim_thread_heap(grant_alloc());
            alloc::SizeClass const idle = class_of(kIdleClass);
            BlockIndex const idle_block = block_at(kOpenBlocks + kStepBlocks);
            TickSteps steps{};
            step_until_phase(own, blocks, steps, 1);
            blocks.words.set(idle_block, allocate_raw(own, idle));
            release_raw(own, idle, blocks.words.at(idle_block));
            std::size_t const filled = own.bin_blocks(idle).raw();
            step_until_phase(own, blocks, steps, 0);
            bool const is_kept_while_active = own.bin_blocks(idle).raw() == filled;
            step_until_phase(own, blocks, steps, 1);
            step_until_phase(own, blocks, steps, 0);
            bool const is_halved_when_idle = own.bin_blocks(idle).raw() == filled - filled / 2;
            end_steps(own, blocks, steps);
            return filled >= 2 && is_kept_while_active && is_halved_when_idle;
        });
        return is_halved;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  tick_halves_an_idle_bin: PASSED\n");
}

// A bin of large blocks whose class had a refill in a period of kIdleBinPeriod slow paths keeps
// its blocks at the end of that period.  At the end of the next one, each block goes home, and a
// later take gets the same address again.  The bin of a class with a refill in that second period
// stays.  A block that comes back after that waits for the tick.
void idle_bin_of_large_blocks_goes_home_whole(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_whole, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            alloc::HeapState& own = alloc::claim_thread_heap(grant_alloc());
            alloc::SizeClass const large = class_of(alloc::kFirstIdleClass);
            alloc::SizeClass const smaller = class_of(alloc::kFirstIdleClass - 1);
            alloc::SizeClass const used = class_of(alloc::kSizeClassCount);
            BlockIndex const first = block_at(kOpenBlocks + kStepBlocks);
            BlockIndex const second = block_at(kOpenBlocks + kStepBlocks + 1);
            TickSteps steps{};
            step_until_phase(own, blocks, steps, 1);
            release_raw(own, smaller, allocate_raw(own, smaller));
            std::size_t const in_smaller = own.bin_blocks(smaller).raw();
            blocks.words.set(first, allocate_raw(own, large));
            blocks.words.set(second, allocate_raw(own, large));
            release_raw(own, large, blocks.words.at(second));
            release_raw(own, large, blocks.words.at(first));
            step_until_phase(own, blocks, steps, 2 * alloc::kIdleBinPeriod - 2);
            release_raw(own, used, allocate_raw(own, used));
            step_until_phase(own, blocks, steps, 2 * alloc::kIdleBinPeriod - 1);
            bool const is_kept_while_active = own.bin_blocks(large).raw() == 2;
            step_until_phase(own, blocks, steps, 2 * alloc::kIdleBinPeriod);
            bool const is_home = own.bin_blocks(large).raw() == 0 && own.bin_blocks(smaller).raw() == in_smaller
                              && own.bin_blocks(used).raw() == 1;
            alloc::AddressWord const again = allocate_raw(own, large);
            bool const is_same_address = again == blocks.words.at(first);
            step_until_phase(own, blocks, steps, 8 * alloc::kIdleBinPeriod);
            release_raw(own, large, again);
            step_until_phase(own, blocks, steps, alloc::kHeapTickPeriod - 1);
            bool const is_late = own.bin_blocks(large).raw() == 1;
            step_until_phase(own, blocks, steps, 0);
            bool const is_home_at_the_tick = own.bin_blocks(large).raw() == 0;
            end_steps(own, blocks, steps);
            return in_smaller != 0 && is_kept_while_active && is_home && is_same_address && is_late
                && is_home_at_the_tick;
        });
        return is_whole;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  idle_bin_of_large_blocks_goes_home_whole: PASSED\n");
}

// A thread ends when its last turn saw a large class in use, and a block of a second large class
// stays live.  The next thread adopts the heap and frees that block.  The bin keeps it past the first
// turn, as in a fresh heap.  With the classes of the ended thread, the turn would give the block home,
// and the address of a later take would depend on the calls of that thread.
void adopted_heap_forgets_the_used_classes(TestRunnerCtx const& test) {
    ::fixy::thread::ThreadOptions const one_cpu = options_on_this_cpu();
    core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
    [[maybe_unused]] auto [is_sound, scratch] = core::with_mut(std::move(held), [&one_cpu](Blocks& blocks) noexcept {
        BlockIndex const live = block_at(kOpenBlocks + kStepBlocks);
        alloc::SizeClass const used = class_of(alloc::kSizeClassCount);
        alloc::SizeClass const of_live = class_of(alloc::kFirstIdleClass);
        alloc::ChunkOwner const ended = on_thread_with(one_cpu, [&blocks, live, used, of_live] noexcept {
            alloc::HeapState& own = alloc::claim_thread_heap(grant_alloc());
            TickSteps steps{};
            step_until_phase(own, blocks, steps, 1);
            blocks.words.set(live, allocate_raw(own, of_live));
            release_raw(own, used, allocate_raw(own, used));
            step_until_phase(own, blocks, steps, alloc::kIdleBinPeriod + 1);
            end_steps(own, blocks, steps);
            return own.self();
        });
        return on_thread_with(one_cpu, [&blocks, live, of_live, ended] noexcept {
            alloc::HeapState& own = alloc::claim_thread_heap(grant_alloc());
            TickSteps steps{};
            release_raw(own, of_live, blocks.words.at(live));
            step_until_phase(own, blocks, steps, alloc::kIdleBinPeriod + 1);
            bool const is_kept = own.bin_blocks(of_live).raw() == 1;
            end_steps(own, blocks, steps);
            return own.self() == ended && is_kept;
        });
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  adopted_heap_forgets_the_used_classes: PASSED\n");
}

// A seat of a sleep roster on the calling thread searches until the outbox of
// the thread holds no open envelope.  Each search before the first park reads
// the open envelopes of the frees of the caller, so the seat parks, and a
// waker on a second thread wakes it.  The search after the wake reads no open
// envelope only when the park flushed the outbox.  A waker that woke the seat
// 8 times with no end stops the search, and the call gives false.
[[nodiscard]] bool search_until_the_outbox_is_empty() noexcept {
    using Roster = ::fixy::concurrent::SleepRoster<1>;
    ::fixy::FixedArray<::fixy::concurrent::WorkerPlace, 1> const places{};
    Roster roster{places.view(), ::foundation::os::WaitBudget::zero()};
    core::Atomic<bool> has_ended{false};
    core::Atomic<bool> should_stop{false};
    ::foundation::effects::cap::Nondet const snapshot = ::foundation::effects::testing::test().nondet;
    auto const waker = [&roster, &has_ended, &should_stop, snapshot](::fixy::thread::BesideIndex) noexcept {
        ParkCtx const ctx{::foundation::effects::testing::bg()};
        for (std::uint32_t wake = 0; wake < 8 && !has_ended.load_acquire(); ++wake) {
            while (!has_ended.load_acquire() && roster.counts(snapshot).sleeping == 0)
                CRUCIBLE_SPIN_PAUSE;
            roster.wake_one(ctx, ::fixy::concurrent::RosterWorker{0});
        }
        should_stop.store_release(true);
        roster.wake_one(ctx, ::fixy::concurrent::RosterWorker{0});
    };
    auto const searcher = [&roster, &has_ended, &should_stop]() noexcept {
        ParkCtx const ctx{::foundation::effects::testing::bg()};
        Roster::Seat seat = roster.claim_seat(::fixy::concurrent::RosterWorker{0});
        auto const search = [&should_stop](::fixy::concurrent::SearchReach /*reach*/) noexcept -> ::fixy::Option<bool> {
            if (open_envelopes_of_thread() == 0) return ::fixy::some(true);
            if (should_stop.load_acquire()) return ::fixy::some(false);
            return ::fixy::none;
        };
        bool const was_flushed = seat.find_work(ctx, search).expect("a search of the seat gives a value");
        std::move(seat).release();
        has_ended.store_release(true);
        return was_flushed;
    };
    return ::fixy::thread::run_beside_each(
               ParkCtx{::foundation::effects::testing::bg()}, ::fixy::thread::ThreadOptions{},
               ::fixy::thread::BesideCount<1>::check(1).expect("one waker"), waker, searcher)
        .expect("the host starts the waker");
}

// A wait of a pair latch that parks posts the outbox of its thread before its
// park.  The waiter frees the blocks, which opens envelopes on its thread, and
// waits.  The opener opens the latch only after the waiter parked, so the wait
// takes the park path.  True when the waiter holds no open envelope after the
// wait.
[[nodiscard]] bool latch_park_posts_the_outbox(Blocks& blocks) noexcept {
    ::fixy::concurrent::PairLatch latch{};
    bool is_flushed = false;
    auto waiter = [&latch, &blocks, &is_flushed]() noexcept {
        free_open(blocks);
        ParkCtx const ctx{::foundation::effects::testing::bg()};
        latch.wait<::fixy::concurrent::SpinFor<0_us>>(ctx, []() noexcept {});
        is_flushed = open_envelopes_of_thread() == 0;
    };
    auto opener = [&latch]() noexcept {
        while (!latch.is_parked_for_test(::fixy::TestRunnerCtx{::foundation::effects::testing::test()}))
            CRUCIBLE_SPIN_PAUSE;
        ParkCtx const ctx{::foundation::effects::testing::bg()};
        latch.open(ctx);
    };
    ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                         ::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                                         "the opener opens one latch after its waiter parks on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(waiter), std::move(opener))
        .expect("the host starts the waiter and the opener");
    return is_flushed;
}

// A waiter of a blocking lock that sleeps posts the outbox of its thread
// before its sleep.  The waiter frees the blocks and takes the lock.  The
// holder keeps the lock until it reads a futex sleep of the waiter, so the
// waiter takes the sleep path.  True when the waiter holds no open envelope
// after it took the lock.
[[nodiscard]] bool lock_sleep_posts_the_outbox(Blocks& blocks) noexcept {
    struct LockTag final {};
    ::fixy::spin::BlockingLocked<std::uint64_t, LockTag, ::fixy::GateLevel{1}> locked{};
    core::Atomic<bool> is_holding{false};
    bool is_flushed = false;
    auto holder = [&locked, &is_holding]() noexcept {
        ParkCtx const ctx{::foundation::effects::testing::bg()};
        locked.with(ctx, [&locked, &is_holding](std::uint64_t& count) noexcept {
            is_holding.store_release(true);
            while (locked.count_sleeps_for_test(::fixy::TestRunnerCtx{::foundation::effects::testing::test()}) == 0)
                CRUCIBLE_SPIN_PAUSE;
            ++count;
        });
    };
    auto waiter = [&locked, &is_holding, &blocks, &is_flushed]() noexcept {
        free_open(blocks);
        ParkCtx const ctx{::foundation::effects::testing::bg()};
        while (!is_holding.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
        locked.with(ctx, [](std::uint64_t& count) noexcept { ++count; });
        is_flushed = open_envelopes_of_thread() == 0;
    };
    ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                         ::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                                         "the holder keeps one lock until its waiter sleeps on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(holder), std::move(waiter))
        .expect("the host starts the holder and the waiter");
    return is_flushed;
}

// The deadline of the wait with a deadline: 10 s, which the wait never
// reaches, because its condition holds at its second call.
constexpr std::uint64_t kDeadlineNanos = 10000000000ULL;

// A wait of an event count, in each of its three forms, and a park of a park
// word flush the outbox of the thread before they can park.  The condition
// of each one reads the count of the open envelopes of its thread at its call
// after the flush, and holds, so no thread sleeps there.  A seat of a sleep
// roster, a blocking lock and a pair latch flush it before they sleep, and
// those cases sleep on purpose.
void parks_post_each_open_envelope(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
        [[maybe_unused]] auto [is_posted, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            for (std::size_t position = 0; position < kOpenBlocks; ++position) {
                blocks.words.set(block_at(position), allocate_raw(heap, class_at(position)));
            }
            heap.flush_bins();
            bool const is_flushed_by_wait = on_other_thread([&blocks] noexcept {
                free_open(blocks);
                ParkCtx const ctx{::foundation::effects::testing::bg()};
                ::fixy::concurrent::EventCount events{};
                // A spin of no time calls the condition one time, before the
                // flush.  The next call comes after the flush.
                std::size_t calls = 0;
                std::size_t open_after = kClasses;
                ::fixy::concurrent::wait_for<::fixy::concurrent::SpinFor<0_us>>(
                    ctx, events, [&calls, &open_after]() noexcept {
                        ++calls;
                        if (calls == 1) return false;
                        open_after = open_envelopes_of_thread();
                        return true;
                    });
                return calls == 2 && open_after == 0;
            });
            bool const is_home_after_wait = holds_each_block(heap);
            for (std::size_t position = 0; position < kOpenBlocks; ++position) {
                blocks.words.set(block_at(position), allocate_raw(heap, class_at(position)));
            }
            heap.flush_bins();
            // The form with a lent object, which a channel push takes.
            bool const is_flushed_by_lent_wait = on_other_thread([&blocks] noexcept {
                free_open(blocks);
                ParkCtx const ctx{::foundation::effects::testing::bg()};
                ::fixy::concurrent::EventCount events{};
                std::size_t calls = 0;
                std::size_t open_after = kClasses;
                ::fixy::concurrent::wait_for<::fixy::concurrent::SpinFor<0_us>>(
                    ctx, events, calls, [&open_after](std::size_t& lent_calls) noexcept {
                        ++lent_calls;
                        if (lent_calls == 1) return false;
                        open_after = open_envelopes_of_thread();
                        return true;
                    });
                return calls == 2 && open_after == 0;
            });
            bool const is_home_after_lent_wait = holds_each_block(heap);
            for (std::size_t position = 0; position < kOpenBlocks; ++position) {
                blocks.words.set(block_at(position), allocate_raw(heap, class_at(position)));
            }
            heap.flush_bins();
            // The form with a deadline, which a channel receive takes.  The
            // condition holds at the call after the flush, so the deadline
            // never passes.
            bool const is_flushed_by_deadline_wait = on_other_thread([&blocks] noexcept {
                free_open(blocks);
                ParkCtx const ctx{::foundation::effects::testing::bg()};
                ::fixy::concurrent::EventCount events{};
                auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx);
                ::fixy::futex::Deadline const deadline =
                    ::fixy::futex::Deadline::after(
                        clock, ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx),
                        kDeadlineNanos)
                        .expect("the monotonic clock gives a reading");
                std::size_t calls = 0;
                std::size_t open_after = kClasses;
                ::fixy::concurrent::EventWaitEnd const end =
                    ::fixy::concurrent::wait_for<::fixy::concurrent::SpinFor<0_us>>(
                        ctx, events,
                        [&calls, &open_after]() noexcept {
                            ++calls;
                            if (calls == 1) return false;
                            open_after = open_envelopes_of_thread();
                            return true;
                        },
                        deadline);
                return end == ::fixy::concurrent::EventWaitEnd::notified && calls == 2 && open_after == 0;
            });
            bool const is_home_after_deadline_wait = holds_each_block(heap);
            for (std::size_t position = 0; position < kOpenBlocks; ++position) {
                blocks.words.set(block_at(position), allocate_raw(heap, class_at(position)));
            }
            heap.flush_bins();
            bool const is_flushed_by_park = on_other_thread([&blocks] noexcept {
                free_open(blocks);
                ParkCtx const ctx{::foundation::effects::testing::bg()};
                ::fixy::concurrent::ParkWord const word{
                    ::fixy::concurrent::mint_park_seed(ctx, ::fixy::concurrent::mint_fenced_fence(ctx))};
                std::size_t open_at_park = kClasses;
                ::fixy::concurrent::ParkEnd const end = word.park_unless(ctx, [&open_at_park]() noexcept {
                    open_at_park = open_envelopes_of_thread();
                    return true;
                });
                return end == ::fixy::concurrent::ParkEnd::had_work && open_at_park == 0;
            });
            bool const is_home_after_park = holds_each_block(heap);
            for (std::size_t position = 0; position < kOpenBlocks; ++position) {
                blocks.words.set(block_at(position), allocate_raw(heap, class_at(position)));
            }
            heap.flush_bins();
            bool const is_flushed_by_roster = on_other_thread([&blocks] noexcept {
                free_open(blocks);
                return search_until_the_outbox_is_empty();
            });
            bool const is_home_after_roster = holds_each_block(heap);
            for (std::size_t position = 0; position < kOpenBlocks; ++position) {
                blocks.words.set(block_at(position), allocate_raw(heap, class_at(position)));
            }
            heap.flush_bins();
            bool const is_flushed_by_lock = lock_sleep_posts_the_outbox(blocks);
            bool const is_home_after_lock = holds_each_block(heap);
            for (std::size_t position = 0; position < kOpenBlocks; ++position) {
                blocks.words.set(block_at(position), allocate_raw(heap, class_at(position)));
            }
            heap.flush_bins();
            bool const is_flushed_by_latch = latch_park_posts_the_outbox(blocks);
            return is_flushed_by_wait && is_home_after_wait && is_flushed_by_lent_wait && is_home_after_lent_wait
                && is_flushed_by_deadline_wait && is_home_after_deadline_wait && is_flushed_by_park
                && is_home_after_park && is_flushed_by_roster && is_home_after_roster && is_flushed_by_lock
                && is_home_after_lock && is_flushed_by_latch && holds_each_block(heap);
        });
        return is_posted;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  parks_post_each_open_envelope: PASSED\n");
}

// True when a wait posts the open envelopes of its thread before it sleeps.  A
// waiter frees the blocks of an owner, which opens envelopes, and calls
// wait_until(is_home).  That call waits for a thread that acts only when the owner
// holds each block again.  So the blocks come home while the waiter waits, and not
// after the wait.  A wait with no post leaves the owner at the failure bound of its
// own wait.  The owner waits for its blocks inside of hold, so the waiter can wait for a
// lock or a gate that the owner holds.
template <class WaitUntil, class Hold>
[[nodiscard]] bool posts_before_it_sleeps(Blocks& blocks, WaitUntil const& wait_until, Hold const& hold) noexcept {
    core::Atomic<bool> has_blocks{false};
    core::Atomic<bool> is_home{false};
    bool is_empty_after_wait = false;
    auto owner = [&blocks, &has_blocks, &is_home, &hold]() noexcept {
        alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
        for (std::size_t position = 0; position < kOpenBlocks; ++position) {
            blocks.words.set(block_at(position), allocate_raw(heap, class_at(position)));
        }
        heap.flush_bins();
        // The heap is the one of this thread, so no lock keeps a borrow of it.
        hold([&has_blocks]() noexcept {
            has_blocks.store_release(true);
            bounded_wait::wait_for("the blocks that a waiter freed",
                                   []() noexcept { return holds_each_block(alloc::current_heap()); });
        });
        is_home.store_release(true);
    };
    auto waiter = [&blocks, &has_blocks, &is_home, &is_empty_after_wait, &wait_until]() noexcept {
        while (!has_blocks.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
        free_open(blocks);
        wait_until(is_home);
        is_empty_after_wait = open_envelopes_of_thread() == 0;
    };
    ::fixy::thread::run_joined_raw_probe(grant_bg(), ::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                                         "the waiter frees blocks of the owner on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(owner), std::move(waiter))
        .expect("the host starts the owner and the waiter");
    return is_empty_after_wait;
}

// An owner that holds nothing while it waits for its blocks.
constexpr auto kHoldsNothing = [](auto const& wait_for_the_blocks) noexcept { wait_for_the_blocks(); };

// Waits for the owner of the blocks (the posts of a wait).
void spin_until(core::Atomic<bool> const& is_home) noexcept {
    while (!is_home.load_acquire())
        CRUCIBLE_SPIN_PAUSE;
}

// A thread that joins a longer thread posts its open envelopes before it sleeps.
void join_posts_each_open_envelope(TestRunnerCtx const& test) {
    auto const join = [](core::Atomic<bool> const& is_home) noexcept {
        ::fixy::thread::run_joined(grant_bg(), ::fixy::thread::ThreadOptions{}, [&is_home]() noexcept {
            spin_until(is_home);
        }).expect("the host starts the thread that the joiner waits for");
    };
    core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
    [[maybe_unused]] auto [is_flushed, scratch] = core::with_mut(std::move(held), [&join](Blocks& blocks) noexcept {
        return posts_before_it_sleeps(blocks, join, kHoldsNothing);
    });
    CRUCIBLE_TEST_ASSERT(test, is_flushed);
    pass(test, "  join_posts_each_open_envelope: PASSED\n");
}

// A starter that waits for the report of its thread posts its open envelopes before
// it sleeps.  The thread tells its start only when the owner holds each block again.
void start_report_wait_posts_each_open_envelope(TestRunnerCtx const& test) {
    auto const wait_for_the_start = [](core::Atomic<bool> const& is_home) noexcept {
        ::fixy::thread::StartReport const report{};
        auto tell = [&is_home, &report]() noexcept {
            CRUCIBLE_FATAL_INVARIANT(report.keep_to_the_end(grant_bg()));
            spin_until(is_home);
            report.tell_started(grant_bg());
        };
        [[maybe_unused]] auto [ended, is_started] =
            ::fixy::thread::run_beside(grant_bg(), ::fixy::thread::ThreadOptions{}, std::move(tell),
                                       [&report]() noexcept { return report.wait(grant_bg()).is_ok(); })
                .expect("the host starts the thread that tells its start");
        CRUCIBLE_FATAL_INVARIANT(is_started);
    };
    core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
    [[maybe_unused]] auto [is_flushed, scratch] =
        core::with_mut(std::move(held), [&wait_for_the_start](Blocks& blocks) noexcept {
            return posts_before_it_sleeps(blocks, wait_for_the_start, kHoldsNothing);
        });
    CRUCIBLE_TEST_ASSERT(test, is_flushed);
    pass(test, "  start_report_wait_posts_each_open_envelope: PASSED\n");
}

// The context of a take of a lock, which owns neither IO nor Block.
[[nodiscard]] constexpr auto grant_lock() noexcept {
    using ::foundation::effects::Effect;
    return grant_bg().in_row<::foundation::effects::Row<Effect::Bg, Effect::Alloc, Effect::Div>>();
}

// A thread whose wait sleeps by itself posts its open envelopes before the sleep: each of the
// two polls of a session, a take of a lock, and a call of a gate whose body runs on another
// thread.  Nobody wakes these waits, so a wait with no post keeps the blocks to its end.
void naps_post_each_open_envelope(TestRunnerCtx const& test) {
    namespace watch = ::fixy::session::watch;
    core::Box<Blocks> held = core::mint_box<Blocks>(::foundation::effects::testing::test().alloc);
    [[maybe_unused]] auto [is_flushed, scratch] = core::with_mut(std::move(held), [](Blocks& blocks) noexcept {
        bool const is_flushed_by_poll = posts_before_it_sleeps(
            blocks,
            [](core::Atomic<bool> const& is_home) noexcept {
                watch::wait_scope wait{watch::endpoint_id{}};
                while (!is_home.load_acquire())
                    wait.poll(grant_bg());
            },
            kHoldsNothing);
        bool const is_flushed_by_poll_on = posts_before_it_sleeps(
            blocks,
            [](core::Atomic<bool> const& is_home) noexcept {
                ::foundation::os::NapWord const word{};
                watch::wait_scope wait{watch::endpoint_id{}};
                while (!is_home.load_acquire())
                    wait.poll_on(grant_bg(), word);
                wait.end_on(word);
            },
            kHoldsNothing);
        ::foundation::Locked<std::uint64_t> locked{};
        bool const is_flushed_by_lock = posts_before_it_sleeps(
            blocks,
            [&locked](core::Atomic<bool> const& /*is_home*/) noexcept {
                locked.with(grant_lock(), [](std::uint64_t& count) noexcept { ++count; });
            },
            [&locked](auto const& wait_for_the_blocks) noexcept {
                locked.with(grant_lock(), [&wait_for_the_blocks](std::uint64_t& count) noexcept {
                    wait_for_the_blocks();
                    ++count;
                });
            });
        ::fixy::handle::Once gate{};
        bool const is_flushed_by_gate = posts_before_it_sleeps(
            blocks,
            [&gate](core::Atomic<bool> const& /*is_home*/) noexcept { gate.call(grant_bg(), []() noexcept {}); },
            [&gate](auto const& wait_for_the_blocks) noexcept { gate.call(grant_bg(), wait_for_the_blocks); });
        return is_flushed_by_poll && is_flushed_by_poll_on && is_flushed_by_lock && is_flushed_by_gate;
    });
    CRUCIBLE_TEST_ASSERT(test, is_flushed);
    pass(test, "  naps_post_each_open_envelope: PASSED\n");
}

// An address outside the window of the heap, such as an address of the C
// library or of a stack, ends the process at the ambient free.  A word that
// reached the bin would be the next block of its class for a new owner.
void foreign_address_dies_at_the_ambient_free(TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            alloc::HeapState& heap = alloc::claim_thread_heap(grant_alloc());
            static_cast<void>(allocate_raw(heap, class_of(2)));
            alloc::AddressWord const foreign{std::uint64_t{4096}};
            release_any_raw(heap, class_of(2), foreign);
            // The old code put the word on top of the bin: this allocation
            // gave it out, and the child ended with no abort.
            static_cast<void>(allocate_raw(heap, class_of(2)));
        },
        "is outside the window of the heap");
    pass(test, "  foreign_address_dies_at_the_ambient_free: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    sixty_three_threads_free_into_one_heap(test);
    first_free_of_a_foreign_block_claims_a_heap(test);
    if constexpr (alloc::kWordsPassTheBitmap) {
        second_remote_free_dies_at_the_refill(test);
    } else {
        envelope_fills_the_bin_with_no_bitmap_work(test);
        waiting_envelopes_fill_the_bin_one_at_a_time(test);
    }
    refill_of_another_class_leaves_the_words(test);
    words_past_half_a_bin_go_home(test);
    full_envelopes_of_a_class_post_with_no_flush(test);
    slow_path_takes_some_envelopes(test);
    flush_outbox_posts_each_open_envelope(test);
    one_way_frees_reuse_their_envelopes(test);
    second_remote_free_dies_at_the_drain(test);
    second_remote_free_dies_when_its_envelope_goes_home(test);
    foreign_address_dies_at_the_ambient_free(test);
    flush_thread_outbox_posts_each_open_envelope(test);
    tick_posts_the_open_envelopes(test);
    tick_gives_the_waiting_envelopes_home(test);
    tick_drains_many_envelopes_in_slices(test, DrainFlips::none);
    tick_drains_many_envelopes_in_slices(test, DrainFlips::between_slices);
    adopted_heap_starts_a_drain_of_its_own(test);
    tick_halves_an_idle_bin(test);
    idle_bin_of_large_blocks_goes_home_whole(test);
    adopted_heap_forgets_the_used_classes(test);
    parks_post_each_open_envelope(test);
    join_posts_each_open_envelope(test);
    start_report_wait_posts_each_open_envelope(test);
    naps_post_each_open_envelope(test);
    pass(test, "test_alloc_remote: PASSED\n");
    return 0;
}
