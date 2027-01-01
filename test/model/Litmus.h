#pragma once

// The parts that the small programs of the tests of the model checker share.
//
//   Cell             a word whose operations name their order
//   is_part_run      the choice between the parts of a test
//   search_part_of_run
//                    the part of a search that the arguments of the program name
//   is_large_run     the choice between the sizes of the gate and the large ones
//   pick_spin_budget no spin before a sleep, or one that ends only for its cause
//   run_owning_threads
//                    threads whose bodies own linear values, such as the ends of a channel
//   with_channel     the channel of a scope mint and its ends, on a brand with a name
//   expect_success   a search with no failure, and its size
//   expect_failure   a search that must fail for one reason, and the replay of it
//   expect_orders    the orders of a source file that some programs do not need

#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/SlotScope.h>
#include <fixy/os/Args.h>
#include <foundation/Linear.h>
#include <foundation/core/AtomicWord.h>
#include <foundation/os/WaitBudget.h>

#include <cstdint>
#include <utility>

namespace crucible::test::model {

struct Cell final {
    std::uint32_t value = 0;

    template <::foundation::core::detail::WordOrder Order>
    [[nodiscard]] std::uint32_t load() const noexcept {
        return ::foundation::core::detail::load_word<Order>(value);
    }
    template <::foundation::core::detail::WordOrder Order>
    void store(std::uint32_t next) noexcept {
        ::foundation::core::detail::store_word<Order>(value, next);
    }
    template <::foundation::core::detail::WordOrder Order>
    std::uint32_t add(std::uint32_t delta) noexcept {
        return ::foundation::core::detail::fetch_add_word<Order>(value, delta);
    }
};

// True when the first argument of the program is the name of a part.  A test whose search
// takes too long for one test runs each part as a test of its own (model_test of
// test/model/CMakeLists.txt).
[[nodiscard]] inline bool is_part_run(::fixy::TextView part) noexcept {
    return ::fixy::os::args().get(1).value_or(::fixy::CText{""}).view() == part;
}

// The part of the search of a program (SearchPart of test/model/Search.h).  The two arguments
// behind the name of a part are the alternative of the first choice and the count of the
// alternatives.  With no such arguments, the program runs the whole search.
[[nodiscard]] inline SearchPart search_part_of_run() noexcept {
    auto const number_at = [](std::size_t place) noexcept {
        return ::fixy::parse<std::uint16_t>(::fixy::os::args().get(place).value_or(::fixy::CText{"0"}).view())
            .expect("the part of a search is a number and a count");
    };
    return SearchPart{.index = number_at(2), .count = number_at(3)};
}

// True when the first argument of the program is large.  A test then runs its large
// sizes, which take minutes or hours.  No preset runs them.  The text of the test has
// the command and its last result with the date.
[[nodiscard]] inline bool is_large_run() noexcept { return is_part_run("large"); }

// The budget of a spin before a sleep: none, or one whose spin ends only for its cause.  A
// search with it needs is_counter_still, so no spin ends because of its time.  Such a spin
// has no execution of its own here: its looks give the thread more knowledge and change
// nothing, and the thread then goes on as with no budget.
[[nodiscard]] inline ::foundation::os::WaitBudget pick_spin_budget(Run run) noexcept {
    using ::foundation::os::SpinCounterTicks;
    if (run.pick(2) == 0) return ::foundation::os::WaitBudget::zero();
    return ::foundation::os::WaitBudget::of(SpinCounterTicks{std::uint64_t{1}}, ::foundation::os::kLeastCheckPauses,
                                            SpinCounterTicks{std::uint64_t{0}});
}

// No execution of body fails.  Writes the size of the search.
template <class Body>
void expect_success(::fixy::TextView name, Body const& body, Limits limits = Limits{}) noexcept {
    Explored const explored = explore(name, limits, body);
    ::fixy::report(::fixy::Sink::Out, "  {}: {} executions, {} repeats, {} steps\n", name, explored.executions,
                   explored.repeats, explored.steps);
}

// The orders of the range of the source file that body does not need, one at a time, are
// questions (check_orders of test/model/Runtime.h).  The text of the test gives the reason
// of each.
template <class Body>
void expect_orders(::fixy::TextView file, ::fixy::TextView questions, Body const& body, Limits limits = Limits{},
                   OrderRange range = OrderRange{}) noexcept {
    OrderText const found = check_orders("each program", file, range, limits, body);
    if (found.view() == questions) return;
    ::fixy::report(::fixy::Sink::Err, "the orders of {} with no failure in a weaker form:\n{}", file, found.view());
    ::fixy::fatal("the orders that a test does not need are different from its text");
}

// The body of a thread that owns a linear value and moves it out.  A second call of such a
// body would give the value two times, so the call takes the body out and gives it to the once
// door (foundation/Linear.h).
template <class Body>
class OwningBody final {
    ::fixy::Option<Body> body_;

public:
    explicit OwningBody(Body body) noexcept : body_{::fixy::Option<Body>::some(std::move(body))} {}
    void operator()() noexcept {
        ::foundation::linear::call_once(body_.take().expect("a thread runs its body one time"));
    }
    // The end after the join.
    void expect_run() && noexcept { std::move(body_).expect_none("each thread ran its body"); }
};
template <class... Bodies>
void run_owned_bodies(Run run, OwningBody<Bodies>... bodies) noexcept {
    run.threads(bodies...);
    (std::move(bodies).expect_run(), ...);
}

// Runs each of bodies in a thread of its own, as Run::threads does.  Each body can own linear
// values.
template <class... Bodies>
void run_owning_threads(Run run, Bodies... bodies) noexcept {
    run_owned_bodies(run, OwningBody<Bodies>{std::move(bodies)}...);
}

// Builds the channel of Shape from given, calls body with it and with its ends, and then
// calls at_end with it and with the key of the scope, as the mint of the channel does.  The
// checker keeps the body of a thread in a CallRef, and a closure with a scope brand fits none.
// So the channel takes a brand with a name, through the scope door of the mint.
struct ModelBrand final {};
template <class Shape, class Given, class Body, class AtEnd>
void with_channel(Given const& given, Body&& body, AtEnd const& at_end) noexcept {
    using Channel = typename Shape::template channel<ModelBrand>;
    static_cast<void>(
        ::fixy::concurrent::detail::slot_scope::ScopeDoor::run<Channel>(given, static_cast<Body&&>(body), at_end));
}

// The search of body fails, the reason starts with reason, and the choices give the
// failure again.
template <class Body>
void expect_failure(::fixy::TextView name, ::fixy::TextView reason, Body const& body,
                    Limits limits = Limits{}) noexcept {
    Explored const explored = search(limits, body);
    bool has_reason = false;
    bool has_replay = false;
    for (Failure const& failure : explored.failure) {
        ::fixy::report(::fixy::Sink::Out, "  {}: fails in execution {}: {}\n", name, explored.executions,
                       failure.reason.view());
        has_reason = failure.reason.view().prefix_up_to(reason.size()) == reason;
        for (Failure const& again : replay(limits, failure.choices.view(), body))
            has_replay = again.reason == failure.reason && again.choices == failure.choices;
    }
    if (explored.failure.is_none()) ::fixy::fatal("the search did not find the failure of a program");
    if (!has_reason) ::fixy::fatal("the search found a failure for a different reason");
    if (!has_replay) ::fixy::fatal("the choices of a failure did not give the failure again");
}

}  // namespace crucible::test::model
