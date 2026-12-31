// A foreground reads and takes each publication whole, and it gets the last one
// (crucible/PublicationSlot.h), in each execution of some small programs.
//
// The writer stands for the publish stage.  It fills a region, which is a plain word, and gives it
// with its terms.  Then it gives the same region again with newer terms, or another region.  The
// reader stands for the foreground.  Six facts hold:
//   - The reader sees the region as the writer filled it.  A read that no order puts after the fill
//     is a race, and the checker refuses it.
//   - A publication has a region and terms that the writer gave together.
//   - The reader never goes back to an earlier publication.
//   - While the slot holds a region, a look and a take give one.  The writer can stand still at any
//     place inside its give for as long as the read runs.
//   - No publication is taken two times.
//   - After the last give, the reader took the last publication, or it finds it in the slot.

#include "Litmus.h"
#include "Runtime.h"

#include <crucible/PublicationSlot.h>
#include <fixy/Core.h>
#include <foundation/SoleWriterProof.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
using model::expect_orders;
using model::expect_success;

struct Stage final {
    template <class Role>
    [[nodiscard]] static constexpr ::foundation::SoleWriterProof<Stage, Role> prove_sole_writer() noexcept {
        return {};
    }
};

// A region with its name.  The writer fills the content before the first give.
struct StoredRegion final {
    std::uint64_t name = 0;
    std::uint32_t content = 0;
};

// The number of a publication, from 1.
struct Terms final {
    std::uint64_t number = 0;
};

struct Parts final {
    using Stage = ::Stage;
    using Stored = StoredRegion;
    using Terms = ::Terms;
};
using Slot = crucible::PublicationSlot<Parts>;

// The two regions of a program, and the slot.
struct World final {
    StoredRegion first{.name = 1};
    StoredRegion second{.name = 2};
    Slot slot{};
};

constexpr std::uint32_t kFilled = 7;

void give(Slot& slot, StoredRegion const& region, std::uint64_t number) noexcept {
    slot.give(Stage{}, ::fixy::erase_brand(::fixy::to(region)), Terms{.number = number});
}

// The writer gives the first region Repeats times, and then the second region in the same way when
// HasSecond is true.
template <std::uint64_t Repeats, bool HasSecond>
struct Writer final {
    static constexpr std::uint64_t kLast = HasSecond ? 2 * Repeats : Repeats;

    static void run(World& world) noexcept {
        world.first.content = kFilled;
        for (std::uint64_t number = 1; number <= Repeats; ++number)
            give(world.slot, world.first, number);
        if constexpr (HasSecond) {
            world.second.content = kFilled;
            for (std::uint64_t number = Repeats + 1; number <= kLast; ++number)
                give(world.slot, world.second, number);
        }
    }

    [[nodiscard]] static constexpr std::uint64_t name_of(std::uint64_t number) noexcept {
        return number > Repeats ? 2 : 1;
    }
};

// What the reader had last.
template <class Writer>
class Reader final {
public:
    Reader(model::Run run, Slot& slot) noexcept : run_{run}, slot_{slot} {}

    void look() noexcept {
        bool const has_region = slot_.has_region();
        ::fixy::Option<Slot::Publication> const answer = slot_.look();
        run_.require(answer.is_some() || !has_region, "a look at a held slot gives none");
        for (Slot::Publication const& publication : answer)
            check_(publication);
    }

    void take() noexcept {
        bool const has_region = slot_.has_region();
        ::fixy::Option<Slot::Publication> const answer = slot_.take();
        run_.require(answer.is_some() || !has_region, "a take from a held slot gives none");
        for (Slot::Publication const& publication : answer) {
            check_(publication);
            run_.require(publication.terms.number > taken_, "one publication is taken two times");
            taken_ = publication.terms.number;
        }
    }

    // The writer gave its last publication, so nothing is on its way.
    void end() noexcept {
        take();
        run_.require(taken_ == Writer::kLast, "the last publication did not reach the reader");
        run_.require(!slot_.has_region(), "a take left the slot held");
    }

private:
    void check_(Slot::Publication const& publication) noexcept {
        run_.require(publication.stored->content == kFilled, "a reader has a region before its fill");
        run_.require(publication.stored->name == Writer::name_of(publication.terms.number),
                     "a publication has the terms of another region");
        run_.require(publication.terms.number >= seen_, "a reader went back to an earlier publication");
        seen_ = publication.terms.number;
    }

    model::Run run_;
    Slot& slot_;
    std::uint64_t seen_ = 0;
    std::uint64_t taken_ = 0;
};

// The reader looks Looks times and then takes Takes times beside the writer.
template <std::uint64_t Repeats, bool HasSecond, int Looks, int Takes>
void run_reader(model::Run run) noexcept {
    using Gives = Writer<Repeats, HasSecond>;
    World world{};
    Reader<Gives> reader{run, world.slot};
    run.threads([&]() noexcept { Gives::run(world); },
                [&]() noexcept {
                    for (int turn = 0; turn < Looks; ++turn)
                        reader.look();
                    for (int turn = 0; turn < Takes; ++turn)
                        reader.take();
                });
    reader.end();
}

// The stage finds a slot that a take left empty, and then it reads what the foreground wrote
// before the take.
void run_stage_after_a_take(model::Run run) noexcept {
    World world{};
    std::uint32_t written_before_the_take = 0;
    run.threads(
        [&]() noexcept {
            give(world.slot, world.first, 1);
            if (world.slot.stored(Stage{}).is_none())
                run.require(written_before_the_take == kFilled, "the stage does not see the write before a take");
        },
        [&]() noexcept {
            written_before_the_take = kFilled;
            static_cast<void>(world.slot.take());
        });
}

void run_each_program(model::Run run) noexcept {
    switch (run.pick(5)) {
        case 0:
            return run_reader<2, false, 0, 2>(run);
        case 1:
            return run_reader<1, true, 0, 2>(run);
        case 2:
            return run_reader<2, true, 1, 0>(run);
        case 3:
            return run_reader<1, true, 1, 1>(run);
        default:
            return run_stage_after_a_take(run);
    }
}

// The orders that no program here needs, each with its reason:
//   give         the stage reads its own last number.  A take changes only the mark of the word
//   has_region   the reader reads the region only after a take or a look, which acquires it again.
//                The order is for a caller that acts on the answer alone
//   take         the loads of the copy acquire the entry, and the compare-and-swap refuses a copy
//                that a later publication changed.  After a refusal the next turn loads the word
//                again
//   look         the second load.  The loads of the copy acquire each store that they see, so
//                after a part of a later publication this load finds a later word at each order
constexpr ::fixy::TextView kQuestions{"give: load acquire: relaxed\n"
                                      "has_region: load acquire: relaxed\n"
                                      "take: load acquire: relaxed\n"
                                      "take: cas acq_rel: release\n"
                                      "take: failed cas acquire: relaxed\n"
                                      "look: load acquire: relaxed\n"};

// A reader starts again only after a whole new publication, so the pauses of one place are fewer
// than the publications of the program.  A reader that starts again with no new publication
// passes this count, and the search then fails.
[[nodiscard]] constexpr model::Limits limits_of(std::uint32_t publications) noexcept {
    return model::Limits{.idle_pauses = publications - 1};
}

}  // namespace

int main() {
    expect_success("takes of one region two times", run_reader<2, false, 0, 2>, limits_of(2));
    expect_success("takes of one region three times", run_reader<3, false, 0, 2>, limits_of(3));
    expect_success("takes of two regions", run_reader<1, true, 0, 2>, limits_of(2));
    expect_success("a take of two regions two times", run_reader<2, true, 0, 1>, limits_of(4));
    expect_success("looks at one region three times", run_reader<3, false, 2, 0>, limits_of(3));
    expect_success("looks at two regions two times", run_reader<2, true, 1, 0>, limits_of(4));
    expect_success("a look and a take of two regions", run_reader<1, true, 1, 1>, limits_of(2));
    expect_success("the stage after a take", run_stage_after_a_take, limits_of(1));
    expect_orders("PublicationSlot.h", kQuestions, run_each_program, limits_of(4));
    return 0;
}
