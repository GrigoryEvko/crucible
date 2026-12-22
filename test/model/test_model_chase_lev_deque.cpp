// The deque of fixy/concurrent/ChaseLevDeque.h gives each item to one thread, one
// time, in each execution of some small programs.
//
// The owner pushes and pops at the bottom, and thieves steal at the top.  The deque has
// two cells, so the programs also use a cell again.  Each item is an index of plain
// data that the owner writes before the push, so an item with no order is a data race.
// After the threads, the owner takes the items that are left, and each item then has
// one taker.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/ChaseLevDeque.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/AtomicWord.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using model::is_large_run;
using enum ::foundation::core::detail::WordOrder;

constexpr std::size_t kCells = 2;
constexpr std::size_t kMostItems = 4;
using Item = ::fixy::Index<kMostItems>;
using Deque = cc::ChaseLevDeque<std::uint32_t, kCells>;

// The data of the items, and the count of the takes of each item by one thread.
class Goods final {
public:
    void write(Item item) noexcept { data_.set(item, kFirst + item.raw()); }
    [[nodiscard]] bool has(Item item) const noexcept { return data_.at(item) == kFirst + item.raw(); }

private:
    static constexpr std::size_t kFirst = 10;
    ::fixy::FixedArray<std::size_t, kMostItems> data_{};
};
class Takes final {
public:
    void add(model::Run run, Goods const& goods, std::uint32_t raw) noexcept {
        Item const item = Item::check(raw).expect("the deque gives an item that nobody pushed");
        run.require(goods.has(item), "a thread has the item and not its data");
        counts_.set(item, counts_.at(item) + 1);
    }
    [[nodiscard]] std::uint32_t of(Item item) const noexcept { return counts_.at(item); }

private:
    ::fixy::FixedArray<std::uint32_t, kMostItems> counts_{};
};

// One deque with its owner and at most two thieves.  Its end gives the claim of the owner
// back.
class[[= ::foundation::linear::scope_end_door{}]] Yard final {
public:
    explicit Yard(model::Run run) noexcept : run_{run} {}
    ~Yard() { std::move(ends_.owner).release(); }
    Yard(Yard const&) = delete("the ends of the deque name this object");
    Yard& operator=(Yard const&) = delete("the ends of the deque name this object");

    // The steps of the owner.
    void push() noexcept {
        Item const item = Item::check(pushed_).expect("a program pushes at most kMostItems items");
        goods_.write(item);
        // A full deque gives the item back, and the owner takes it.
        std::uint32_t const raw = ::fixy::saturating_narrow<std::uint32_t>(pushed_);
        if (ends_.owner.push_bottom(raw).is_err()) owned_.add(run_, goods_, raw);
        ++pushed_;
    }
    bool pop() noexcept {
        for (std::uint32_t const item : ends_.owner.pop_bottom()) {
            owned_.add(run_, goods_, item);
            return true;
        }
        return false;
    }

    // One steal of the thief that holds takes.
    cc::StealResult steal(Takes& takes) noexcept {
        cc::StealResult result = cc::StealResult::Success;
        ends_.stealer.steal_top().match([&](std::uint32_t item) noexcept { takes.add(run_, goods_, item); },
                                        [&](cc::StealEmpty) noexcept { result = cc::StealResult::Empty; },
                                        [&](cc::StealRetry) noexcept { result = cc::StealResult::Retry; });
        return result;
    }

    // After the threads: the owner takes the rest, and each item has one taker.
    void finish(Takes const& first, Takes const& second = Takes{}) noexcept {
        while (pop()) {}
        for (Item const item : ::fixy::IndexRange<kMostItems>{}) {
            std::uint32_t const takes = owned_.of(item) + first.of(item) + second.of(item);
            run_.require(takes <= 1, "two threads have one item");
            run_.require(takes == (item.raw() < pushed_ ? 1U : 0U), "an item is lost");
        }
    }

private:
    model::Run run_;
    Deque deque_{};
    cc::DequeEnds<std::uint32_t, kCells> ends_ = cc::mint_chase_lev_ends(deque_);
    Goods goods_{};
    std::size_t pushed_ = 0;
    Takes owned_{};
};

// A program of the owner and two thieves.  Each sign of the script of the owner is one
// step: a plus is a push and a minus is a pop.
struct Program final {
    ::fixy::TextView name{};
    ::fixy::TextView owner{};
    std::uint32_t first_steals = 0;
    std::uint32_t second_steals = 0;
};

void run_program(model::Run run, Program const& program) noexcept {
    Yard yard{run};
    Takes first{};
    Takes second{};
    auto steal = [&yard](Takes& takes, std::uint32_t count) noexcept {
        for (; count != 0; --count)
            yard.steal(takes);
    };
    run.threads(
        [&]() noexcept {
            for (char const step : program.owner) {
                if (step == '+')
                    yard.push();
                else
                    yard.pop();
            }
        },
        [&]() noexcept { steal(first, program.first_steals); },
        [&]() noexcept { steal(second, program.second_steals); });
    yard.finish(first, second);
}

// One thief and the owner race for the last item.  A thief with two steals passes an
// owner that pops the item above.  The third push finds the deque full, or it uses the
// cell of a stolen item again.  In the second round, the deque was empty before.
constexpr ::fixy::FixedArray<Program, 5> kPrograms{
    Program{.name = "one item", .owner = "+-", .first_steals = 1},
    Program{.name = "two items", .owner = "++--", .first_steals = 2},
    Program{.name = "a full deque", .owner = "+++--", .first_steals = 2},
    Program{.name = "a second round", .owner = "+-+-", .first_steals = 2},
    Program{.name = "two thieves", .owner = "++-", .first_steals = 1, .second_steals = 1}};

// The sizes for a person.  The command is
//
//   test_model_chase_lev_deque large
//
// Its result of 2026-12-22, in 153 s of one core: no failure, and the check of the orders
// gives kQuestions too.
//   three steals                 962 executions and 3510 repeats
//   two thieves with two steals  37412 executions and 156487 repeats
//   two rounds with two thieves  64953 executions and 267649 repeats
constexpr ::fixy::FixedArray<Program, 3> kLargePrograms{
    Program{.name = "three steals", .owner = "+++---", .first_steals = 3},
    Program{.name = "two thieves with two steals", .owner = "+++--", .first_steals = 2, .second_steals = 2},
    Program{.name = "two rounds with two thieves", .owner = "++-+-", .first_steals = 2, .second_steals = 2}};

// A thief that no other thread disturbs never gets StealRetry.
void run_lone_thief(model::Run run) noexcept {
    Yard yard{run};
    Takes stolen{};
    run.threads(
        [&]() noexcept {
            yard.push();
            yard.push();
        },
        [&]() noexcept {
            run.require(yard.steal(stolen) != cc::StealResult::Retry, "a lone thief lost its steal");
            run.require(yard.steal(stolen) != cc::StealResult::Retry, "a lone thief lost its steal");
        });
    yard.finish(stolen);
}

// A second thread takes the role of the owner when the flag says that the role is free.
// The flag must give an order.  With a relaxed flag, the claim of the second thread can
// read the word from before the release, and it then ends the process.
template <::foundation::core::detail::WordOrder Store, ::foundation::core::detail::WordOrder Load>
void run_next_owner(model::Run run) noexcept {
    Deque deque{};
    model::Cell is_free{};
    std::uint32_t data = 0;
    run.threads(
        [&]() noexcept {
            auto ends = cc::mint_chase_lev_ends(deque);
            data = 7;
            run.require(ends.owner.push_bottom(1).is_ok(), "an empty deque is full");
            std::move(ends.owner).release();
            is_free.store<Store>(1);
        },
        [&]() noexcept {
            while (is_free.load<Load>() == 0)
                CRUCIBLE_SPIN_PAUSE;
            auto ends = cc::mint_chase_lev_ends(deque);
            bool has_item = false;
            for (std::uint32_t const item : ends.owner.pop_bottom())
                has_item = item == 1;
            run.require(has_item, "the next owner does not see the item of the last owner");
            run.require(data == 7, "the next owner does not see the data of the last owner");
            std::move(ends.owner).release();
        });
}

// The orders of ChaseLevDeque.h that no program here needs, one at a time.  Each fence is
// necessary in its seq_cst form: with a weaker one, the owner and a thief have one item.
// A push and the first step of a pop store bottom with release order, and a thief loads
// it with acquire order.  These three carry the data of an item.
//
//   the cells        The order of bottom also orders the item, so the cell needs none.
//   the first load of top in a steal
//                    The fence after it gives it acquire order.
//   the loads of top by the owner, and the order of the compare-and-swap
//                    One read-modify-write takes an item because it is atomic, and the
//                    two fences order top and bottom.  The item needs no order from top.
//   the stores of bottom after a pop with no item, or of the last item
//                    A thief that reads such a bottom finds no item that it can win.
//
// The model has no load buffering, and two pairs of these orders matter only with it: one
// pair must stay whole (the orders of a cell of fixy/concurrent/ChaseLevDeque.h).  So this
// list is a question for a person and no permission.
constexpr ::fixy::TextView kQuestions{"push_bottom_: load acquire: relaxed\n"
                                      "push_bottom_: store release: relaxed\n"
                                      "pop_bottom_: load acquire: relaxed\n"
                                      "pop_bottom_: store release: relaxed\n"
                                      "pop_bottom_: load acquire: relaxed\n"
                                      "pop_bottom_: cas seq_cst: acq_rel, acquire, release, relaxed\n"
                                      "pop_bottom_: store release: relaxed\n"
                                      "steal_top_: load acquire: relaxed\n"
                                      "steal_top_: load acquire: relaxed\n"
                                      "steal_top_: cas seq_cst: acq_rel, acquire, release, relaxed\n"};

template <std::size_t Count>
void run_one_of(model::Run run, ::fixy::FixedArray<Program, Count> const& programs) noexcept {
    auto const place = ::fixy::Index<Count>::check(run.pick(Count)).expect("the pick is below the count");
    run_program(run, programs.at(place));
}

// The programs of the check of the orders.
void run_each_program(model::Run run) noexcept {
    if (run.pick(2) == 0) return run_next_owner<release, acquire>(run);
    run_one_of(run, kPrograms);
}

}  // namespace

int main() {
    if (is_large_run()) {
        for (Program const& program : kLargePrograms)
            expect_success(program.name, [&](model::Run run) noexcept { run_program(run, program); });
        expect_orders("ChaseLevDeque.h", kQuestions, [](model::Run run) noexcept { run_one_of(run, kLargePrograms); });
        return 0;
    }
    for (Program const& program : kPrograms)
        expect_success(program.name, [&](model::Run run) noexcept { run_program(run, program); });
    expect_success("a lone thief", run_lone_thief);
    expect_success("the next owner", run_next_owner<release, acquire>);
    expect_failure("the next owner with no order", "the program ended the process", run_next_owner<relaxed, relaxed>);
    expect_orders("ChaseLevDeque.h", kQuestions, run_each_program);
    return 0;
}
