// Each granule of a space of the large blocks has one owner, and an owner sees each write of the owner before it, in
// each execution of some small programs.
//
// The programs call the space of foundation/alloc/LargeSpace.h with a small table of their own.  Each block is a whole count
// of units of kFewestGranules granules, and its bytes are here one plain word for each unit.  So two owners of one unit at
// the same time are a data race, and so is an owner that does not see the give before its take.  The records are plain words
// too, apart from the state and the link.
//
//   Two gives of blocks beside each other.  Each thread takes the turn when it is free, and it puts its block onto the
//   stack when it is not.  Then the space is one hole.
//   A give beside a take of the same count.  The take gets the place of the block, or a place past the last block.
//   A give while the turn is busy beside the end of that turn and one more take.
//   Three gives of blocks beside each other.  The gives of the neighbors read and change the record of a block while its
//   owner asks it with no turn.
//   A thread that moves the pages of free granules away beside a take and a give.  No owner has such a granule then.
//   A step of the purge beside a take and a give of the free block that is due.  The word of a granule becomes zero in
//   the call of the kernel, and no owner has the granule then.
//   Two steps of the purge beside a take of a longer block.  It stands in the last hole and behind it, or behind the call,
//   and the pass goes on at the start of a run.
//   A thread that looks at a free place with no frame and does not use it, beside a take of the same count.  The new block
//   has a frame bit for each granule.
//
// One program fails on purpose: a call of the kernel for a free block that no list of the space names, beside a take.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/alloc/LargeSpace.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace alloc = ::foundation::alloc;
using alloc::GranuleRun;
using alloc::LargeSpace;
using alloc::PassEnd;
using model::expect_failure;
using model::expect_success;

constexpr alloc::TurnMark kOwnMark = alloc::mark_of_process(0);
constexpr std::uint32_t kUnit = alloc::kFewestGranules;
constexpr std::uint32_t kUnits = 32;
constexpr std::uint32_t kGranules = kUnits * kUnit;
constexpr std::uint32_t kBlock = 3 * kUnit;
using Unit = ::fixy::Index<kUnits>;

// A space with its table, and a word for each unit.
class Program final {
public:
    Program() noexcept { space_.start(GranuleRun{0, kUnit}, table_.place()); }
    Program(Program const&) = delete("the space holds the address of the table");
    Program& operator=(Program const&) = delete("the space holds the address of the table");

    [[nodiscard]] LargeSpace& space() noexcept { return space_; }

    // The place of a block of the thread with the turn, as LargeBlocks picks it.
    [[nodiscard]] GranuleRun pick(std::uint32_t count) noexcept {
        space_.drain();
        alloc::FreePlace place = space_.take(count);
        if (place.is_empty()) place = space_.take_top(space_.find_top(count));
        alloc::NoOldRuns old{};
        return space_.note_frames(static_cast<alloc::FreePlace&&>(place), old).run;
    }
    // A take of a thread that waits for the turn.  The short take comes first, as in LargeBlocks.
    [[nodiscard]] GranuleRun take(std::uint32_t count) noexcept {
        alloc::ShortTake const begun = space_.take_short(count, kOwnMark);
        GranuleRun run{begun.first, count};
        if (begun.end == alloc::ShortEnd::owned) return run;
        if (begun.end == alloc::ShortEnd::busy)
            while (!space_.try_take_turn(kOwnMark))
                CRUCIBLE_SPIN_PAUSE;
        if (begun.end == alloc::ShortEnd::placed) {
            alloc::NoOldRuns old{};
            static_cast<void>(space_.note_frames(space_.place_of(begun), old));
        } else {
            run = pick(count);
        }
        space_.end_turn();
        return run;
    }
    void give(GranuleRun run) noexcept {
        if (!space_.try_give(run, kOwnMark)) ::fixy::fatal("the space refused a live block");
    }

    void write(GranuleRun run, std::uint32_t word) noexcept {
        for (std::uint32_t at = run.first; at != run.end(); at += kUnit)
            words_.set(index_(at), word);
    }
    [[nodiscard]] bool holds(GranuleRun run, std::uint32_t word) const noexcept {
        bool is_whole = true;
        for (std::uint32_t at = run.first; at != run.end(); at += kUnit)
            is_whole = is_whole && words_.at(index_(at)) == word;
        return is_whole;
    }

    // One step of the purge.  The call writes zero into the granules, as a page with no frame reads.
    void purge() noexcept {
        while (!space_.try_take_turn(kOwnMark))
            CRUCIBLE_SPIN_PAUSE;
        space_.drain();
        static_cast<void>(space_.step_pass(kGranules));
        space_.end_turn();
        for (GranuleRun const& run : space_.runs_in_call())
            write(run, 0);
        while (!space_.try_take_turn(kOwnMark))
            CRUCIBLE_SPIN_PAUSE;
        space_.end_call([](std::size_t) noexcept { return false; });
        space_.end_turn();
    }

    // A thread of a different node looks at the place of a block and does not use it.
    void refuse_place(std::uint32_t count) noexcept {
        if (!space_.try_take_turn(kOwnMark)) return;
        space_.drain();
        alloc::FreePlace place = space_.take(count);
        if (!place.is_empty()) space_.put_back(static_cast<alloc::FreePlace&&>(place));
        space_.end_turn();
    }

    // The frames of a free unit go to a chunk.  The kernel makes the pages read zero with no turn.
    void move_pages() noexcept {
        if (!space_.try_take_turn(kOwnMark)) return;
        space_.drain();
        alloc::FreePlace place = space_.take_framed(kUnit);
        space_.end_turn();
        if (place.is_empty()) return;
        write(GranuleRun{place.first(), kUnit}, 0);
        while (!space_.try_take_turn(kOwnMark))
            CRUCIBLE_SPIN_PAUSE;
        space_.give_unframed(static_cast<alloc::FreePlace&&>(place));
        space_.end_turn();
    }

    // The threads ended.  The space has the count of blocks, and its records, lists and bits agree.
    void check_end(model::Run run, std::uint32_t blocks) noexcept {
        space_.drain();
        LargeSpace::Census const census = space_.census();
        run.require(census.is_whole, "the records of the space do not agree with its lists");
        run.require(census.blocks == blocks, "the space has another count of blocks");
    }

private:
    [[nodiscard]] static Unit index_(std::uint32_t granule) noexcept {
        return Unit::check(granule / kUnit).expect("a program uses few units");
    }

    // The words end where the records begin.
    struct Table final {
        ::fixy::FixedArray<alloc::GranuleWord, kGranules / alloc::kGranulesOfWord> words{};
        ::fixy::FixedArray<alloc::RunRecord, kUnits> records{};

        [[nodiscard]] alloc::SpaceTable place() const noexcept {
            return records.with_element(::fixy::index<0>(), [](alloc::RunRecord const& first) noexcept {
                return alloc::SpaceTable::around(first);
            });
        }
    };
    Table table_{};
    ::fixy::FixedArray<std::uint32_t, kUnits> words_{};
    LargeSpace space_{};
};

void run_two_gives(model::Run run) noexcept {
    Program program{};
    GranuleRun const low = program.take(kBlock);
    GranuleRun const high = program.take(kBlock);
    run.threads([&]() noexcept { program.give(low); }, [&]() noexcept { program.give(high); });
    program.check_end(run, 0);
    run.require(program.space().census().holes == 1, "two free blocks beside each other are not one hole");
}

void run_give_beside_a_take(model::Run run) noexcept {
    Program program{};
    GranuleRun const block = program.take(kBlock);
    program.write(block, 1);
    run.threads(
        [&]() noexcept {
            run.require(program.holds(block, 1), "a different thread wrote a granule of a block");
            program.give(block);
        },
        [&]() noexcept {
            GranuleRun const own = program.take(kBlock);
            program.write(own, 2);
            run.require(program.holds(own, 2), "a different thread wrote a granule of a block");
            program.give(own);
        });
    program.check_end(run, 0);
}

// The first thread has the turn when the second one gives, so the block can wait on the stack.
void run_give_beside_a_busy_turn(model::Run run) noexcept {
    Program program{};
    GranuleRun const block = program.take(kBlock);
    program.write(block, 1);
    run.threads(
        [&]() noexcept {
            GranuleRun const first = program.take(kBlock + kUnit);
            GranuleRun const second = program.take(kBlock);
            program.write(first, 3);
            program.write(second, 4);
            run.require(program.holds(first, 3) && program.holds(second, 4), "two blocks share a granule");
        },
        [&]() noexcept { program.give(block); });
    program.check_end(run, 2);
}

// The gives of the neighbors change the links of the record of the block while its owner reads the run and the state.
void run_three_gives(model::Run run) noexcept {
    Program program{};
    GranuleRun const low = program.take(kBlock);
    GranuleRun const block = program.take(kBlock);
    GranuleRun const high = program.take(kBlock);
    program.write(block, 1);
    run.threads(
        [&]() noexcept {
            run.require(program.space().block_at(block.first) == block, "the record of a live block names another run");
            run.require(program.holds(block, 1), "a different thread wrote a granule of a block");
            program.give(block);
        },
        [&]() noexcept {
            program.give(low);
            program.give(high);
            GranuleRun const own = program.take(kBlock);
            program.write(own, 3);
            run.require(program.holds(own, 3), "two blocks share a granule");
        });
    program.check_end(run, 1);
}

void run_purge_beside_a_take(model::Run run) noexcept {
    Program program{};
    GranuleRun const block = program.take(kBlock);
    GranuleRun const wall = program.take(kUnit);
    program.write(block, 1);
    program.give(block);
    // The first pass sees the free block, so the next one returns it.
    program.purge();
    program.space().start_pass();
    run.threads([&]() noexcept { program.purge(); },
                [&]() noexcept {
                    GranuleRun const own = program.take(kBlock);
                    program.write(own, 5);
                    run.require(program.holds(own, 5), "the kernel took the frame of a live block");
                    program.give(own);
                });
    program.give(wall);
    program.check_end(run, 0);
}

void run_purge_beside_a_longer_take(model::Run run) noexcept {
    Program program{};
    GranuleRun const wall = program.take(kUnit);
    GranuleRun const block = program.take(kBlock);
    program.give(block);
    program.purge();
    program.space().start_pass();
    run.threads(
        [&]() noexcept {
            program.purge();
            program.purge();
        },
        [&]() noexcept {
            GranuleRun const own = program.take(kBlock + 2 * kUnit);
            program.write(own, 7);
            run.require(program.holds(own, 7), "the kernel took the frame of a live block");
        });
    program.give(wall);
    program.check_end(run, 1);
}

void run_refused_place_beside_a_take(model::Run run) noexcept {
    Program program{};
    GranuleRun const block = program.take(kBlock);
    GranuleRun const wall = program.take(kUnit);
    program.give(block);
    for (int pass = 0; pass < 2; ++pass) {
        program.purge();
        program.space().start_pass();
    }
    run.threads([&]() noexcept { program.refuse_place(kBlock); },
                [&]() noexcept {
                    GranuleRun const own = program.take(kBlock);
                    program.write(own, 8);
                    run.require(program.holds(own, 8), "two blocks share a granule");
                });
    program.give(wall);
    program.check_end(run, 1);
}

void run_moved_pages_beside_a_take(model::Run run) noexcept {
    Program program{};
    GranuleRun const block = program.take(kBlock);
    GranuleRun const wall = program.take(kUnit);
    program.write(block, 1);
    program.give(block);
    run.threads([&]() noexcept { program.move_pages(); },
                [&]() noexcept {
                    GranuleRun const own = program.take(kBlock);
                    program.write(own, 6);
                    run.require(program.holds(own, 6), "a chunk took the frame of a live block");
                    program.give(own);
                });
    program.give(wall);
    program.check_end(run, 0);
}

// The call of the purge with no list of its granules: the space gives the due block to a take while the kernel has it.
void run_call_with_no_list(model::Run run) noexcept {
    Program program{};
    GranuleRun const block = program.take(kBlock);
    program.write(block, 1);
    program.give(block);
    run.threads([&]() noexcept { program.write(block, 0); },
                [&]() noexcept {
                    GranuleRun const own = program.take(kBlock);
                    program.write(own, 5);
                });
}

}  // namespace

int main() {
    expect_success("two gives", run_two_gives);
    expect_success("a give beside a take", run_give_beside_a_take);
    expect_success("a give beside a busy turn", run_give_beside_a_busy_turn);
    expect_success("three gives", run_three_gives);
    expect_success("a purge beside a take", run_purge_beside_a_take);
    expect_success("a purge beside a longer take", run_purge_beside_a_longer_take);
    expect_success("a refused place beside a take", run_refused_place_beside_a_take);
    expect_success("moved pages beside a take", run_moved_pages_beside_a_take);
    expect_failure("a call with no list", "a data race", run_call_with_no_list);
    return 0;
}
