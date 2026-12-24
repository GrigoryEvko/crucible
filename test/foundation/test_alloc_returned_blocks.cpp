// The remote free with a full envelope table (the full table of
// foundation/alloc/Envelope.h).
//
//   - Two owners take blocks of 32 and of 16 bytes and wait.  A third thread frees
//     the two kinds in turns while the table is full.  Each block goes home, and
//     the count of the claimed envelopes does not move.
//   - The same for blocks of each class, from the least slot to the largest run.
//   - A block of a thread that ended goes home at the claim of its heap.
//   - The count of the claims stays at a full table, also when it is the largest
//     count of its type, so no claim gives the first envelope a second time.
//   - Each refill of a heap that runs on gives at most kSlowPathEnvelopes blocks of
//     its list home.
//   - A second release of a block on the list ends the process at the block, also
//     when a different block came between the two, which makes a circle.  The release
//     of an address inside a slot ends it too.
//   - A write after a release that changes the link ends the process.
//   - A thread that posts one to three words at a time takes at most kFreeClaims
//     envelopes, and each block goes home.  A second release of a block in one post
//     then ends the process at the post, in each order of the words.  A second
//     release over two runs, or over an envelope and a run, ends it at the drain.
//   - A child of a fork gives the blocks on the list of its heap home, and it drops
//     and counts a block of a heap that the repair sealed.
//
// The testing door of foundation/heap/RootTesting.h writes the count of the
// claimed envelopes, so no test holds two million of them.

#include <foundation/alloc/Envelope.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/ReturnedBlocks.h>
#include <foundation/alloc/Root.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/RootTesting.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "this_cpu.h"

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;
using ::foundation::heap::RawHeap;
using ::foundation::heap::RootTesting;

[[nodiscard]] ::foundation::effects::Test grant() noexcept { return ::foundation::effects::testing::test(); }

// The blocks of each kind in a test.
constexpr std::size_t kBlocks = 4096;
using BlockIndex = core::Index<kBlocks>;
using BlockList = core::FixedArray<alloc::AddressWord, kBlocks>;

[[nodiscard]] alloc::SizeClass class_of(std::size_t value) noexcept {
    return alloc::SizeClass::check(core::narrow<std::uint8_t>(value).expect("a class of the test lies below 256"))
        .expect("a class of the test lies in 1 to 64");
}

[[nodiscard]] alloc::HeapState& own_heap() noexcept { return alloc::claim_thread_heap(grant().alloc); }

void free_any(alloc::SizeClass size_class, alloc::AddressWord block) noexcept {
    RawHeap::release_any(grant(), alloc::current_heap(), size_class, block);
}

// True when no slot of the heap is taken after a drain and a flush of the bins.
[[nodiscard]] bool holds_each_block(alloc::HeapState& heap) noexcept {
    heap.flush_bins();
    alloc::HeapCensus const census = heap.census();
    return census.taken_slots().raw() == 0 && census.binned_blocks().raw() == 0
        && census.slabs_with_wrong_bitmap().raw() == 0;
}

// The value of body, which runs on a second thread that the call joins.
template <class Body>
[[nodiscard]] auto on_other_thread(Body body, ::fixy::thread::ThreadOptions const& options = {}) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values =
        ::fixy::thread::run_joined(bg, options, std::move(body)).expect("the host starts the thread of the test");
    return values.at(::fixy::index<0>());
}

// The full table for the time of body: no claim finds a fresh envelope.  The spare
// envelopes of the heap of the caller would hide the list, so a test frees more
// blocks than those envelopes hold, or it starts with a fresh heap.
template <class Body>
void with_full_table(std::uint32_t count, Body const& body) noexcept {
    std::uint32_t const before = RootTesting::set_claimed_envelopes(grant(), count);
    body();
    std::uint32_t const after = RootTesting::set_claimed_envelopes(grant(), before);
    CRUCIBLE_TEST_ASSERT(TestRunnerCtx{grant()}, after == count);
}

// The turns of the owners and of the thread that frees.
enum class Turn : std::uint32_t {
    take,
    free,
    drain,
};

void wait_for(core::Atomic<Turn> const& turn, Turn wanted) noexcept {
    while (turn.load_acquire() != wanted)
        CRUCIBLE_SPIN_PAUSE;
}

// The body of an owner: it takes a block of the class for each place, waits while
// the other thread frees them, and then holds each slot free again.
[[nodiscard]] auto owner_body(BlockList& blocks, alloc::SizeClass size_class, core::Atomic<std::uint32_t>& filled,
                              core::Atomic<Turn>& turn, core::Atomic<std::uint32_t>& home) noexcept {
    return [&blocks, size_class, &filled, &turn, &home]() noexcept {
        alloc::HeapState& heap = own_heap();
        for (BlockIndex const index : core::IndexRange<kBlocks>{})
            blocks.set(index, RawHeap::allocate(grant(), heap, size_class));
        heap.flush_bins();
        static_cast<void>(filled.fetch_add_acq_rel(1));
        wait_for(turn, Turn::drain);
        if (holds_each_block(heap)) static_cast<void>(home.fetch_add_acq_rel(1));
    };
}

void waiting_owners_get_each_block_back(TestRunnerCtx const& test) {
    core::Box<BlockList> larger = core::mint_box<BlockList>(grant().alloc);
    core::Box<BlockList> least = core::mint_box<BlockList>(grant().alloc);
    core::Atomic<std::uint32_t> filled{0};
    core::Atomic<std::uint32_t> home{0};
    core::Atomic<Turn> turn{Turn::take};
    std::size_t blocks_on_lists = 0;
    auto freeing = [&larger, &least, &filled, &turn, &blocks_on_lists]() noexcept {
        while (filled.load_acquire() != 2)
            CRUCIBLE_SPIN_PAUSE;
        with_full_table(alloc::kEnvelopeCount, [&larger, &least]() noexcept {
            for (BlockIndex const index : core::IndexRange<kBlocks>{}) {
                free_any(class_of(2), larger->at(index));
                free_any(class_of(1), least->at(index));
            }
        });
        blocks_on_lists = 2 * kBlocks;
        turn.store_release(Turn::drain);
    };
    ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, test,
                                         "the blocks and the turns under test are the state of the run",
                                         ::fixy::thread::ThreadOptions{},
                                         owner_body(*larger, class_of(2), filled, turn, home),
                                         owner_body(*least, class_of(1), filled, turn, home), std::move(freeing))
        .expect("the thread door starts the owners and the thread that frees");
    CRUCIBLE_TEST_ASSERT(test, blocks_on_lists == 2 * kBlocks && home.load_acquire() == 2);
    pass(test, "  waiting_owners_get_each_block_back: PASSED\n");
}

// The classes of a test, one block of each, from an owner that waits in the join.
using ClassBlocks = core::FixedArray<alloc::AddressWord, alloc::kSizeClassCount>;

void block_of_each_class_goes_home(TestRunnerCtx const& test) {
    bool const is_home = on_other_thread([] noexcept {
        alloc::HeapState& heap = own_heap();
        ClassBlocks blocks{};
        for (alloc::SizeClassKey const key : core::IndexRange<alloc::kSizeClassCount>{})
            blocks.set(key, RawHeap::allocate(grant(), heap, alloc::SizeClass::of_key(key)));
        heap.flush_bins();
        bool const were_taken = heap.census().taken_slots().raw() != 0;
        bool const is_freed = on_other_thread([blocks] noexcept {
            static_cast<void>(own_heap());
            with_full_table(alloc::kEnvelopeCount, [&blocks]() noexcept {
                for (alloc::SizeClassKey const key : core::IndexRange<alloc::kSizeClassCount>{})
                    free_any(alloc::SizeClass::of_key(key), blocks.at(key));
            });
            return true;
        });
        return were_taken && is_freed && holds_each_block(heap);
    });
    CRUCIBLE_TEST_ASSERT(test, is_home);
    pass(test, "  block_of_each_class_goes_home: PASSED\n");
}

void block_of_an_ended_thread_goes_home_at_the_claim(TestRunnerCtx const& test) {
    // The flush after each release sends the block in a spare envelope while this
    // thread has one, and no owner gives one back.  So most blocks go onto the list.
    constexpr std::size_t kTaken = 512;
    struct Taken final {
        alloc::ChunkOwner owner{};
        core::FixedArray<alloc::AddressWord, kTaken> blocks{};
    };
    // This thread claims its heap first, so its free does not adopt the heap of the
    // ended thread.  A thread adopts the last heap that a thread of its node left, so
    // the two threads run on one CPU.
    static_cast<void>(own_heap());
    ::fixy::thread::ThreadOptions const pinned = options_on_this_cpu();
    Taken const taken = on_other_thread(
        [] noexcept {
            alloc::HeapState& heap = own_heap();
            Taken result{.owner = heap.self(), .blocks = {}};
            for (core::Index<kTaken> const index : core::IndexRange<kTaken>{})
                result.blocks.set(index, RawHeap::allocate(grant(), heap, class_of(4)));
            return result;
        },
        pinned);
    with_full_table(alloc::kEnvelopeCount, [&taken]() noexcept {
        for (core::Index<kTaken> const index : core::IndexRange<kTaken>{}) {
            free_any(class_of(4), taken.blocks.at(index));
            alloc::current_heap().flush_outbox();
        }
    });
    bool const is_adopted = on_other_thread(
        [owner = taken.owner] noexcept {
            alloc::HeapState& heap = own_heap();
            return heap.self() == owner && heap.census().taken_slots().raw() == 0;
        },
        pinned);
    CRUCIBLE_TEST_ASSERT(test, is_adopted);
    pass(test, "  block_of_an_ended_thread_goes_home_at_the_claim: PASSED\n");
}

void full_table_keeps_its_count(TestRunnerCtx const& test) {
    bool const is_home = on_other_thread([] noexcept {
        alloc::HeapState& heap = own_heap();
        core::FixedArray<alloc::AddressWord, 4> blocks{};
        for (core::Index<4> const index : core::IndexRange<4>{})
            blocks.set(index, RawHeap::allocate(grant(), heap, class_of(3)));
        heap.flush_bins();
        bool const is_freed = on_other_thread([blocks] noexcept {
            static_cast<void>(own_heap());
            // One more claim would start the count at zero again.
            with_full_table(~std::uint32_t{0}, [&blocks]() noexcept {
                for (core::Index<4> const index : core::IndexRange<4>{})
                    free_any(class_of(3), blocks.at(index));
            });
            return true;
        });
        return is_freed && holds_each_block(heap);
    });
    CRUCIBLE_TEST_ASSERT(test, is_home);
    pass(test, "  full_table_keeps_its_count: PASSED\n");
}

// A heap that runs on gives the blocks of its list home at its refills, and it does not
// wait for a tick.  The first take of a class is one refill.
void refill_gives_some_listed_blocks_home(TestRunnerCtx const& test) {
    // The list of the test comes from the heap of this thread.  In a build with no
    // sanitizer the owners of the base take their storage from the allocator of the
    // base, so a list of the other thread would be a taken slot of the heap under test.
    core::Box<BlockList> blocks = core::mint_box<BlockList>(grant().alloc);
    bool const is_bounded = on_other_thread([&blocks] noexcept {
        alloc::HeapState& heap = own_heap();
        for (BlockIndex const index : core::IndexRange<kBlocks>{})
            blocks->set(index, RawHeap::allocate(grant(), heap, class_of(24)));
        std::size_t left = heap.census().taken_slots().raw() - heap.census().binned_blocks().raw();
        bool const is_freed = on_other_thread([&blocks] noexcept {
            static_cast<void>(own_heap());
            with_full_table(alloc::kEnvelopeCount, [&blocks]() noexcept {
                for (BlockIndex const index : core::IndexRange<kBlocks>{})
                    free_any(class_of(24), blocks->at(index));
            });
            return true;
        });
        for (std::size_t refill = 0; refill < 3; ++refill) {
            alloc::SizeClass const other = class_of(30 + refill);
            RawHeap::release(grant(), heap, other, RawHeap::allocate(grant(), heap, other));
            alloc::HeapCensus const census = heap.census();
            std::size_t const now = census.taken_slots().raw() - census.binned_blocks().raw();
            // The heap of the second thread can start with some spare envelopes of an
            // ended thread.  The first refill takes them all, and the next ones find
            // the list alone.
            std::size_t const home = left - now;
            if (home < alloc::kSlowPathEnvelopes.raw()) return false;
            if (refill != 0 && home != alloc::kSlowPathEnvelopes.raw()) return false;
            left = now;
        }
        return is_freed && holds_each_block(heap);
    });
    CRUCIBLE_TEST_ASSERT(test, is_bounded);
    pass(test, "  refill_gives_some_listed_blocks_home: PASSED\n");
}

// Runs body in a child process on a heap that has two blocks of the class 4 on its
// list, and gives it the two blocks.  The first one came first.
template <class Body>
void expect_list_dies(TestRunnerCtx const& test, Body body, core::TextView text) {
    expect_dies(
        test,
        [body] noexcept {
            alloc::HeapState& heap = own_heap();
            core::FixedArray<alloc::AddressWord, 2> const blocks{RawHeap::allocate(grant(), heap, class_of(4)),
                                                                 RawHeap::allocate(grant(), heap, class_of(4))};
            heap.flush_bins();
            static_cast<void>(on_other_thread([blocks, body] noexcept {
                static_cast<void>(own_heap());
                with_full_table(alloc::kEnvelopeCount, [&blocks, &body]() noexcept {
                    free_any(class_of(4), blocks.at(core::index<0>()));
                    free_any(class_of(4), blocks.at(core::index<1>()));
                    body(blocks);
                });
                return true;
            }));
            heap.flush_bins();
            core::fatal("the owner drained the list and found nothing");
        },
        text);
}

void second_release_of_a_listed_block_dies(TestRunnerCtx const& test) {
    // The block 0 comes again after the block 1, so the links make a circle.
    expect_list_dies(
        test,
        [](core::FixedArray<alloc::AddressWord, 2> const& blocks) noexcept {
            free_any(class_of(4), blocks.at(core::index<0>()));
        },
        "foundation: a second release of the block at ");
    // The block 1 comes again at once, so it links to itself.
    expect_list_dies(
        test,
        [](core::FixedArray<alloc::AddressWord, 2> const& blocks) noexcept {
            free_any(class_of(4), blocks.at(core::index<1>()));
        },
        "foundation: a second release of the block at ");
    pass(test, "  second_release_of_a_listed_block_dies: PASSED\n");
}

// The word of a block on the list has no place for the low bits of an address, so the
// release itself must find them.
void address_inside_a_slot_dies_at_the_release(TestRunnerCtx const& test) {
    expect_list_dies(
        test,
        [](core::FixedArray<alloc::AddressWord, 2> const& blocks) noexcept {
            free_any(class_of(4), alloc::AddressWord{static_cast<std::uint64_t>(blocks.at(core::index<0>()))
                                                     + sizeof(std::uint64_t)});
        },
        "which is not the first byte of a slot of the class 4");
    pass(test, "  address_inside_a_slot_dies_at_the_release: PASSED\n");
}

// A thread that flushes after each third block posts envelopes with one to three words,
// and the owner waits.  So each post beyond the first kFreeClaims of the heap must keep
// its envelope and send its blocks as a run.
void few_words_keep_their_envelope(TestRunnerCtx const& test) {
    // The list of the test is no slot of the heap under test, as in the test above.
    core::Box<BlockList> blocks = core::mint_box<BlockList>(grant().alloc);
    bool const is_bounded = on_other_thread([&blocks] noexcept {
        alloc::HeapState& heap = own_heap();
        for (BlockIndex const index : core::IndexRange<kBlocks>{})
            blocks->set(index, RawHeap::allocate(grant(), heap, class_of(1)));
        heap.flush_bins();
        std::uint32_t const claimed = on_other_thread([&blocks] noexcept {
            static_cast<void>(own_heap());
            std::uint32_t const before = alloc::alloc_root_.claimed_envelopes();
            for (BlockIndex const index : core::IndexRange<kBlocks>{}) {
                free_any(class_of(1), blocks->at(index));
                if (index.raw() % 3 == 0) alloc::current_heap().flush_outbox();
            }
            alloc::current_heap().flush_outbox();
            return alloc::alloc_root_.claimed_envelopes() - before;
        });
        return claimed <= alloc::kFreeClaims.raw() && holds_each_block(heap);
    });
    CRUCIBLE_TEST_ASSERT(test, is_bounded);
    pass(test, "  few_words_keep_their_envelope: PASSED\n");
}

// Three blocks of the class 4 of the heap that waits.
using ThreeBlocks = core::FixedArray<alloc::AddressWord, 3>;

// Runs a thread in a child process and gives it three blocks of a heap that waits.  The
// words of early go home in an envelope.  Then the thread takes its free claims, and it
// posts the words of late.  At the end the heap drains everything.
template <class Early, class Late>
void expect_posts_die(TestRunnerCtx const& test, Early early, Late late, core::TextView text) {
    expect_dies(
        test,
        [early, late] noexcept {
            alloc::HeapState& heap = own_heap();
            core::FixedArray<alloc::AddressWord, kBlocks / 4> first{};
            for (core::Index<kBlocks / 4> const index : core::IndexRange<kBlocks / 4>{})
                first.set(index, RawHeap::allocate(grant(), heap, class_of(4)));
            ThreeBlocks const blocks{RawHeap::allocate(grant(), heap, class_of(4)),
                                     RawHeap::allocate(grant(), heap, class_of(4)),
                                     RawHeap::allocate(grant(), heap, class_of(4))};
            heap.flush_bins();
            static_cast<void>(on_other_thread([&first, blocks, early, late] noexcept {
                static_cast<void>(own_heap());
                early(blocks);
                alloc::current_heap().flush_outbox();
                for (core::Index<kBlocks / 4> const index : core::IndexRange<kBlocks / 4>{}) {
                    free_any(class_of(4), first.at(index));
                    alloc::current_heap().flush_outbox();
                }
                late(blocks);
                alloc::current_heap().flush_outbox();
                return true;
            }));
            heap.flush_bins();
            core::fatal("the heap drained each post and found nothing");
        },
        text);
}

// The same with no early words, for a run that dies at its own post.
template <class Body>
void expect_run_dies(TestRunnerCtx const& test, Body body) {
    expect_posts_die(test, [](ThreeBlocks const& /*blocks*/) noexcept {}, body, "does not name the block before it");
}

void second_release_over_two_posts_dies_at_the_drain(TestRunnerCtx const& test) {
    constexpr core::TextView text{"foundation: a second release of the block at "};
    auto const no_words = [](ThreeBlocks const& /*blocks*/) noexcept {};
    // A block in two runs, one time as the oldest block and one time as the newest one.
    expect_posts_die(
        test, no_words,
        [](ThreeBlocks const& blocks) noexcept {
            free_any(class_of(4), blocks.at(core::index<0>()));
            free_any(class_of(4), blocks.at(core::index<1>()));
            alloc::current_heap().flush_outbox();
            free_any(class_of(4), blocks.at(core::index<2>()));
            free_any(class_of(4), blocks.at(core::index<0>()));
        },
        text);
    // The newest block of a run again as the oldest block of the next one.
    expect_posts_die(
        test, no_words,
        [](ThreeBlocks const& blocks) noexcept {
            free_any(class_of(4), blocks.at(core::index<0>()));
            free_any(class_of(4), blocks.at(core::index<1>()));
            alloc::current_heap().flush_outbox();
            free_any(class_of(4), blocks.at(core::index<1>()));
            free_any(class_of(4), blocks.at(core::index<2>()));
        },
        text);
    // A block in an envelope and in a run.
    expect_posts_die(
        test, [](ThreeBlocks const& blocks) noexcept { free_any(class_of(4), blocks.at(core::index<0>())); },
        [](ThreeBlocks const& blocks) noexcept { free_any(class_of(4), blocks.at(core::index<0>())); }, text);
    pass(test, "  second_release_over_two_posts_dies_at_the_drain: PASSED\n");
}

void second_release_in_a_run_dies_at_its_post(TestRunnerCtx const& test) {
    // The same block two times, one after the other.
    expect_run_dies(test, [](ThreeBlocks const& blocks) noexcept {
        free_any(class_of(4), blocks.at(core::index<0>()));
        free_any(class_of(4), blocks.at(core::index<0>()));
    });
    // The oldest block again at the end.  The link of its first place would lose the block
    // between the two.
    expect_run_dies(test, [](ThreeBlocks const& blocks) noexcept {
        free_any(class_of(4), blocks.at(core::index<0>()));
        free_any(class_of(4), blocks.at(core::index<1>()));
        free_any(class_of(4), blocks.at(core::index<0>()));
    });
    // Two blocks in the same order two times.  Only the first place shows it.
    expect_run_dies(test, [](ThreeBlocks const& blocks) noexcept {
        free_any(class_of(4), blocks.at(core::index<1>()));
        free_any(class_of(4), blocks.at(core::index<2>()));
        free_any(class_of(4), blocks.at(core::index<1>()));
        free_any(class_of(4), blocks.at(core::index<2>()));
    });
    pass(test, "  second_release_in_a_run_dies_at_its_post: PASSED\n");
}

// Writes a word into the first bytes of a freed block, as a write after a release.
void write_after_release(alloc::AddressWord block, std::uint64_t word) noexcept {
    RawHeap::write_first_word(grant(), block, word);
}

void write_after_a_release_dies_at_the_drain(TestRunnerCtx const& test) {
    // A class byte that names no class.
    expect_list_dies(
        test,
        [](core::FixedArray<alloc::AddressWord, 2> const& blocks) noexcept {
            write_after_release(blocks.at(core::index<1>()), 0xFF);
        },
        "a write after a release changed the link of a freed block");
    // Zero, as the clear of an object writes it.  It is no end of the list, so the
    // block 0 does not get lost in silence.
    expect_list_dies(
        test,
        [](core::FixedArray<alloc::AddressWord, 2> const& blocks) noexcept {
            write_after_release(blocks.at(core::index<1>()), 0);
        },
        "a write after a release changed the link of a freed block");
    // The class 4 and an address outside the window.
    expect_list_dies(
        test,
        [](core::FixedArray<alloc::AddressWord, 2> const& blocks) noexcept {
            write_after_release(blocks.at(core::index<1>()), 0x1104);
        },
        "is outside the window of the heap");
    // The class 4 and an address inside the slot of the block 0.
    expect_list_dies(
        test,
        [](core::FixedArray<alloc::AddressWord, 2> const& blocks) noexcept {
            std::uint64_t const inside = static_cast<std::uint64_t>(blocks.at(core::index<0>())) + 16;
            write_after_release(blocks.at(core::index<1>()), (inside >> alloc::kLeastSlotShift << 8) | 4);
        },
        "which is not the first byte of a slot of its slab");
    pass(test, "  write_after_a_release_dies_at_the_drain: PASSED\n");
}

void child_of_a_fork_takes_its_list(TestRunnerCtx const& test) {
    alloc::AddressWord const sealed =
        on_other_thread([] noexcept { return RawHeap::allocate(grant(), own_heap(), class_of(4)); });
    expect_dies(
        test,
        [sealed] noexcept {
            TestRunnerCtx const child{grant()};
            alloc::HeapState& heap = own_heap();
            alloc::AddressWord const block = RawHeap::allocate(grant(), heap, class_of(4));
            heap.flush_bins();
            static_cast<void>(on_other_thread([block] noexcept {
                static_cast<void>(own_heap());
                with_full_table(alloc::kEnvelopeCount, [block]() noexcept { free_any(class_of(4), block); });
                return true;
            }));
            std::size_t const taken = heap.census().taken_slots().raw();
            RootTesting::wipe_canary(grant());
            std::uint64_t const dropped = alloc::alloc_root_.dropped_blocks();
            // The free is the first slow path after the fork, so it repairs first.
            with_full_table(alloc::kEnvelopeCount, [sealed]() noexcept { free_any(class_of(4), sealed); });
            CRUCIBLE_TEST_ASSERT(child, heap.census().taken_slots().raw() == taken - 1);
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.dropped_blocks() == dropped + 1);
            core::fatal("the child took its list and dropped the block of the sealed heap");
        },
        "the child took its list and dropped the block of the sealed heap");
    pass(test, "  child_of_a_fork_takes_its_list: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    waiting_owners_get_each_block_back(test);
    block_of_each_class_goes_home(test);
    block_of_an_ended_thread_goes_home_at_the_claim(test);
    full_table_keeps_its_count(test);
    refill_gives_some_listed_blocks_home(test);
    second_release_of_a_listed_block_dies(test);
    address_inside_a_slot_dies_at_the_release(test);
    write_after_a_release_dies_at_the_drain(test);
    few_words_keep_their_envelope(test);
    second_release_in_a_run_dies_at_its_post(test);
    second_release_over_two_posts_dies_at_the_drain(test);
    child_of_a_fork_takes_its_list(test);
    pass(test, "test_alloc_returned_blocks: PASSED\n");
    return 0;
}
