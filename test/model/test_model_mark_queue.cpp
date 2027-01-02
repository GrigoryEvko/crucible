// The marks of the forwards reach the detect stage in their order, each with its own words
// (crucible/MarkQueue.h), in each execution of some small programs.
//
// The queue of the programs has two near slots and four slots behind them.  One thread writes marks,
// and the other one walks.  Each program starts in a state that one thread made, so the search holds
// only the steps that the program is about:
//   the change of the place   a mark goes into the queue or into a near slot, as the walk goes on
//   the wrap of the near slots   the program writes a slot again that a walk gave back
//   the wrap of the queue     the program writes over a mark while the stage reads it
// The words of a mark name its number, so a walk that reads a different mark fails.

#include "Litmus.h"
#include "Runtime.h"

#include <crucible/MarkQueue.h>
#include <fixy/Core.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
using crucible::MarkPlace;
using crucible::MarkWords;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;

constexpr std::uint32_t kNear = 2;
constexpr std::uint32_t kQueued = 4;
using Marks = crucible::MarkQueue<kNear, kQueued>;

// The words of the mark with a number.  A slot that no thread wrote has zeros.
[[nodiscard]] MarkWords words_of(std::uint64_t number) noexcept {
    return MarkWords{.point = 100 + number, .end = 200 + number};
}

// The program: it writes the marks from its next number up to a count.  Each second mark is an
// entry, which looks early.
struct Program final {
    std::uint64_t next = 0;

    void write_up_to(Marks const& marks, std::uint64_t count) noexcept {
        for (; next < count; ++next) {
            if (next % 2 == 0) marks.look_early();
            marks.write(words_of(next));
        }
    }
};

// The stage: its place, and the count of the marks that its walks took.
struct Stage final {
    MarkPlace place{};
    std::uint64_t taken = 0;

    // Takes each mark before the limit.
    void walk(model::Run run, Marks const& marks, std::uint64_t limit = ~std::uint64_t{0}) noexcept {
        std::uint64_t least = place.next;
        marks.walk(place, [this, run, limit, &least](MarkWords const& words, bool is_after_loss) noexcept {
            MarkWords const own = words_of(place.next);
            run.require(words.point == own.point && words.end == own.end, "a mark has the words of a different one");
            run.require(is_after_loss ? place.next >= least : place.next == least, "a loss that no walk tells of");
            if (place.next >= limit) return false;
            least = place.next + 1;
            ++taken;
            return true;
        });
    }
};

// Three marks stand, so the near slots are full and the queue has one mark.  The next two marks go
// into the queue or into the near slots, as far as the walks are.  No mark is lost, because the
// stage is never four marks behind a mark of the queue.
void run_change_of_place(model::Run run) noexcept {
    Marks const marks{};
    Program program{};
    Stage stage{};
    program.write_up_to(marks, 3);
    run.threads([&]() noexcept { program.write_up_to(marks, 5); },
                [&]() noexcept {
                    stage.walk(run, marks);
                    stage.walk(run, marks);
                });
    stage.walk(run, marks);
    run.require(stage.taken == 5 && stage.place.next == 5, "a mark is lost with room in the queue");
    run.require(marks.drops() == 0, "the count of the drops has a mark that the stage took");
}

// The stage took one or both of the first two marks, and it walks again while the program writes three
// more.  They use the near slots a second time, as far as the walks give them back.  A walk can stop
// with a near mark left, and the slot of that mark must not change.
void run_wrap_of_near_slots(model::Run run) noexcept {
    Marks const marks{};
    Program program{};
    Stage stage{};
    program.write_up_to(marks, 2);
    stage.walk(run, marks, 1 + run.pick(2));
    run.threads([&]() noexcept { program.write_up_to(marks, 5); },
                [&]() noexcept {
                    stage.walk(run, marks, 3);
                    stage.walk(run, marks);
                });
    stage.walk(run, marks);
    run.require(stage.taken == 5 && stage.place.next == 5, "a mark is lost with room in the queue");
}

// The stage took the two near marks, and the queue is full from mark 2 on.  The program writes over
// mark 2, and over mark 3 too, while the stage reads them.  Only these marks can be lost, and one more
// that the program can write over at any time.
void run_wrap_of_queue(model::Run run) noexcept {
    constexpr std::uint64_t kMarks = 8;
    Marks const marks{};
    Program program{};
    Stage stage{};
    program.write_up_to(marks, 6);
    stage.walk(run, marks, kNear);
    run.threads([&]() noexcept { program.write_up_to(marks, kMarks); }, [&]() noexcept { stage.walk(run, marks); });
    stage.walk(run, marks);
    run.require(stage.place.next == kMarks, "a walk stops before the last mark");
    run.require(stage.taken >= kNear + kQueued - 1 && stage.taken <= kMarks, "a mark that the queue holds is lost");
    run.require(stage.taken + marks.drops() == kMarks, "the count of the drops differs from the marks that are lost");
}

void run_each_program(model::Run run) noexcept {
    std::uint32_t const program = run.pick(3);
    if (program == 0) return run_change_of_place(run);
    if (program == 1) return run_wrap_of_near_slots(run);
    run_wrap_of_queue(run);
}

// The wrong stage takes a new place after a wrap of the near slots.  It then asks for a mark whose
// near slot has a later one.
void run_new_place(model::Run run) noexcept {
    Marks const marks{};
    Program program{};
    Stage stage{};
    program.write_up_to(marks, 2);
    stage.walk(run, marks);
    program.write_up_to(marks, 3);
    Stage late{};
    late.walk(run, marks);
}

// The orders of MarkQueue.h that no program needs, one at a time.  The two stores of a slot of the
// queue, the load of its words, and the count of the marks on both sides are necessary.
//
//   write, look_early, write_ahead_
//                 The program loads the count of the marks and the count that it saw last.  It is the
//                 one writer of both.
//   write_near_, read_near_
//                 The count of the marks carries the words of a near slot to the stage.
//   the store of look_at_taken_
//                 No other thread reads the count that the program saw last.
//   skip_, drops
//                 The stage is the one writer of the count of the drops, and the count carries no
//                 other data to its reader.
//   the store at the end of walk, and the load of look_at_taken_
//                 This pair must stay whole.  It puts each read of a near slot before the next write
//                 there.  With a relaxed pair, a processor can read the slot after it gave the slot
//                 back.  That is load buffering, which the model leaves out.
constexpr ::fixy::TextView kQuestions{"write: load acquire: relaxed\n"
                                      "write: load acquire: relaxed\n"
                                      "look_early: load acquire: relaxed\n"
                                      "drops: load acquire: relaxed\n"
                                      "walk: store release: relaxed\n"
                                      "write_near_: store release: relaxed\n"
                                      "write_near_: store release: relaxed\n"
                                      "write_near_: store release: relaxed\n"
                                      "write_ahead_: load acquire: relaxed\n"
                                      "look_at_taken_: load acquire: relaxed\n"
                                      "look_at_taken_: store release: relaxed\n"
                                      "skip_: load acquire: relaxed\n"
                                      "skip_: store release: relaxed\n"
                                      "read_near_: load acquire: relaxed\n"
                                      "read_near_: load acquire: relaxed\n"};

}  // namespace

int main() {
    expect_success("change of the place", run_change_of_place);
    expect_success("wrap of the near slots", run_wrap_of_near_slots);
    expect_success("wrap of the queue", run_wrap_of_queue);
    expect_failure("a new place after a wrap", "a mark has the words of a different one", run_new_place);
    expect_orders("MarkQueue.h", kQuestions, run_each_program);
    return 0;
}
