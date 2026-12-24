// Each freed block that goes home with no envelope reaches its owner one time and whole, in
// each execution of some small programs.
//
// The programs call the list of foundation/alloc/ReturnedBlocks.h.  A block here is two
// plain words: the link that a push writes into the block, and the last write of the thread
// that freed it.  The owner reads both.  So an owner that reads a block before its push
// ended is a data race, and so is a push that writes a block which the owner has.
//
// The owner takes the list one time or two while the threads push, and one more time after
// each thread ended.  Then it has each block one time.  A program lets the owner give a
// block out again, and a different thread frees it one more time.  So the same address comes
// back to the list during a push of another block.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/alloc/ReturnedBlocks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/AtomicWord.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
using alloc::BlockLink;
using alloc::ReturnedBlock;
using alloc::ReturnedBlocks;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;

// The blocks of a program.
constexpr std::uint32_t kBlocks = 3;
using BlockIndex = ::fixy::Index<kBlocks>;
// The link in a block before its first push: the end of a list.
constexpr BlockLink kNoLink{ReturnedBlock{}};

[[nodiscard]] BlockIndex index_of(std::uint32_t raw) noexcept {
    return BlockIndex::check(raw).expect("a program names a block below kBlocks");
}

// The word of the block of a number.  The addresses of a program are the numbers from one
// on, in units of the least slot, and no block lies there.
[[nodiscard]] ReturnedBlock word_of(std::uint32_t raw) noexcept {
    return ReturnedBlock{alloc::AddressWord{std::uint64_t{raw + 1} << alloc::kLeastSlotShift},
                         alloc::SizeClass::constant<1>()};
}
[[nodiscard]] std::uint32_t number_of(ReturnedBlock word) noexcept {
    return ::fixy::narrow<std::uint32_t>((static_cast<std::uint64_t>(word.block()) >> alloc::kLeastSlotShift) - 1)
        .expect("a program has few blocks");
}

// The list of a program with its blocks: the link in each block, the last write into it by
// the thread that freed it, and the times that it came home.
struct Heap final {
    ReturnedBlocks list{};
    ::fixy::FixedArray<BlockLink, kBlocks> links{kNoLink, kNoLink, kNoLink};
    ::fixy::FixedArray<std::uint32_t, kBlocks> writes{};
    ::fixy::FixedArray<std::uint32_t, kBlocks> homes{};

    // The write of a thread into the block, and the push of the block.
    void free_block(std::uint32_t raw) noexcept {
        writes.set(index_of(raw), raw + 1);
        list.push(word_of(raw), [this, raw](BlockLink link) noexcept { links.set(index_of(raw), link); });
    }

    // The writes of a thread into two blocks, and the push of the two as one run.
    void free_run(std::uint32_t oldest, std::uint32_t newest) noexcept {
        writes.set(index_of(oldest), oldest + 1);
        writes.set(index_of(newest), newest + 1);
        links.set(index_of(newest), BlockLink{word_of(oldest)});
        list.push(word_of(newest), [this, oldest](BlockLink link) noexcept { links.set(index_of(oldest), link); });
    }

    // The owner takes the list, reads each block and counts it.
    void take(model::Run run) noexcept {
        ReturnedBlock next = list.take_all();
        for (std::uint32_t walked = 0; !next.is_none(); ++walked) {
            run.require(walked < kBlocks, "the links of the list make a circle");
            BlockIndex const block = index_of(number_of(next));
            run.require(writes.at(block) == block.raw() + 1, "the owner has a block and not the last write into it");
            writes.set(block, 0);
            homes.set(block, homes.at(block) + 1);
            next = links.at(block).block_before();
        }
    }
};

// Two threads push a block each, or the first one two blocks, while the owner takes the list
// Takes times.
template <std::uint32_t OfTheFirst, int Takes>
void run_two_pushers(model::Run run) noexcept {
    Heap heap{};
    run.threads(
        [&]() noexcept {
            for (std::uint32_t raw = 0; raw < OfTheFirst; ++raw)
                heap.free_block(raw);
        },
        [&]() noexcept { heap.free_block(OfTheFirst); },
        [&]() noexcept {
            for (int turn = 0; turn < Takes; ++turn)
                heap.take(run);
        });
    heap.take(run);
    for (std::uint32_t raw = 0; raw <= OfTheFirst; ++raw)
        run.require(heap.homes.at(index_of(raw)) == 1, "a freed block did not come home one time");
    run.require(!heap.list.has_block(), "the list holds a block after the owner took it all");
}

// One thread pushes a run of two blocks and a second one pushes a block, while the owner
// takes the list.
void run_run_beside_a_block(model::Run run) noexcept {
    Heap heap{};
    run.threads([&]() noexcept { heap.free_run(0, 1); }, [&]() noexcept { heap.free_block(2); },
                [&]() noexcept { heap.take(run); });
    heap.take(run);
    for (std::uint32_t raw = 0; raw < kBlocks; ++raw)
        run.require(heap.homes.at(index_of(raw)) == 1, "a block of a run did not come home one time");
}

// The block 0 comes home, the owner gives it out again, and a different thread frees it one
// more time.  During that time a push of the block 1 can hold the old word of the list.
void run_block_that_comes_back(model::Run run) noexcept {
    Heap heap{};
    core::Atomic<std::uint32_t> given{0};
    heap.free_block(0);
    run.threads([&]() noexcept { heap.free_block(1); },
                [&]() noexcept {
                    heap.take(run);
                    if (heap.homes.at(index_of(0)) == 1) given.store_release(1);
                },
                [&]() noexcept {
                    if (given.load_acquire() == 1) heap.free_block(0);
                });
    // The third thread frees the block again only when it saw that the owner gave it out.
    std::uint32_t const freed_again = heap.writes.at(index_of(0)) == 1 ? 1 : 0;
    std::uint32_t const home_before = heap.homes.at(index_of(0));
    heap.take(run);
    run.require(heap.homes.at(index_of(0)) == home_before + freed_again,
                "a block that comes back did not come home one time for each release");
    run.require(heap.homes.at(index_of(1)) == 1, "a freed block did not come home one time");
}

// A list whose push swaps the word first and writes the link after it, as the push of an
// intrusive queue does.  The owner then finds a block with no link yet.
void run_link_after_the_swap(model::Run run) noexcept {
    core::Atomic<ReturnedBlock> last{ReturnedBlock{}};
    ::fixy::FixedArray<ReturnedBlock, kBlocks> links{};
    auto push = [&](std::uint32_t raw) noexcept {
        ReturnedBlock const before = last.exchange_acq_rel(word_of(raw));
        links.set(index_of(raw), before);
    };
    run.threads([&]() noexcept { push(0); }, [&]() noexcept { push(1); },
                [&]() noexcept {
                    ReturnedBlock const taken = last.exchange_acq_rel(ReturnedBlock{});
                    if (taken.is_none()) return;
                    run.require(links.at(index_of(number_of(taken))) != taken, "a block links to itself");
                });
}

// Two threads that take the newest block alone.  The word of the list that a thread read can
// be old, so its swap puts a block back that is home already.
void run_take_of_one_block(model::Run run) noexcept {
    core::Atomic<ReturnedBlock> last{ReturnedBlock{}};
    core::Atomic<ReturnedBlock> link_of_0{ReturnedBlock{}};
    core::Atomic<ReturnedBlock> link_of_1{ReturnedBlock{}};
    // The times that each block came home: the block 0 in the low half.
    core::Atomic<std::uint32_t> homes{0};
    auto push = [&](std::uint32_t raw) noexcept {
        ReturnedBlock const before = last.load_acquire();
        if (raw == 0) {
            link_of_0.store_release(before);
        } else {
            link_of_1.store_release(before);
        }
        run.require(last.cas_acq_rel(before, word_of(raw)).is_ok() || raw == 1, "the first pushes have no rival");
    };
    auto pop = [&]() noexcept -> ::fixy::Option<std::uint32_t> {
        ReturnedBlock const seen = last.load_acquire();
        if (seen.is_none()) return ::fixy::none;
        ReturnedBlock const next = number_of(seen) == 0 ? link_of_0.load_acquire() : link_of_1.load_acquire();
        if (last.cas_acq_rel(seen, next).is_err()) return ::fixy::none;
        return ::fixy::some(number_of(seen));
    };
    auto count_home = [&](std::uint32_t raw) noexcept {
        static_cast<void>(homes.fetch_add_acq_rel(raw == 0 ? std::uint32_t{1} : std::uint32_t{1} << 16));
    };
    push(0);
    push(1);
    run.threads(
        [&]() noexcept {
            for (std::uint32_t const raw : pop())
                count_home(raw);
        },
        [&]() noexcept {
            ::fixy::Option<std::uint32_t> const first = pop();
            ::fixy::Option<std::uint32_t> const second = pop();
            for (std::uint32_t const raw : second)
                count_home(raw);
            for (std::uint32_t const raw : first)
                push(raw);
        });
    for (int turn = 0; turn < 3; ++turn)
        for (std::uint32_t const raw : pop())
            count_home(raw);
    run.require((homes.load_acquire() & 0xFFFF) <= 1, "a block came home two times after one release");
}

void run_each_program(model::Run run) noexcept {
    switch (run.pick(3)) {
        case 0:
            return run_two_pushers<1, 1>(run);
        case 1:
            return run_run_beside_a_block(run);
        default:
            return run_block_that_comes_back(run);
    }
}

// The orders of ReturnedBlocks.h that no program here needs.  The two that the list needs
// are the release of the swap in push and the acquire of the exchange in take_all.  The
// owner then reads the link and the block after the thread that freed it wrote them.  The
// reasons for the others:
//   push, the load, the failed swap and the acquire of the swap
//                         A push writes the word of the list into its own block.  It reads
//                         no block that the word names.
//   take_all, the release  The owner stores the word none, which publishes nothing.
//   has_block              The exchange after it reads the word again.
//
// It is a question for a person and no permission.
constexpr ::fixy::TextView kQuestions{"push: load acquire: relaxed\n"
                                      "push: cas acq_rel: release\n"
                                      "push: failed cas acquire: relaxed\n"
                                      "take_all: read-modify-write acq_rel: acquire\n"
                                      "has_block: load acquire: relaxed\n"};

}  // namespace

int main() {
    expect_success("two pushers and one take", run_two_pushers<1, 1>);
    expect_success("three blocks and two takes", run_two_pushers<2, 2>);
    expect_success("a run of two blocks beside a block", run_run_beside_a_block);
    expect_success("a block that comes back during a push", run_block_that_comes_back);
    expect_failure("a link after the swap", "a data race", run_link_after_the_swap);
    expect_failure("a take of one block", "a block came home two times after one release", run_take_of_one_block);
    expect_orders("ReturnedBlocks.h", kQuestions, run_each_program);
    return 0;
}
