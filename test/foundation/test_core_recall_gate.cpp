// The gate of foundation/core/RecallGate.h and the slots of foundation/core/RecallSlots.h.
//
// A recall runs its body only while the owner is out, and the owner runs its body only
// while no recall is under way.  A closed gate opens after its recall and at its end.  Of
// two recalls one runs.  One barrier serves the closed gates of some owners.  A gate that a
// lost thread held opens in the child of a fork.  An owner takes a gate back before the body of
// a recall, and it can read another word in place of the gate.  The slots give each value to the owner or
// to the recall, and a closed gate gives the value of a put back.
//
// Two threads: an owner puts and takes one value and changes plain state behind a gate,
// while a second thread recalls both without a pause, with the barrier of the process.  The
// tsan preset runs the test, so two bodies at one time are a race of the plain state.  The
// model program test/model/test_model_recall_gate.cpp searches the orders.

#include <foundation/RecallGateTesting.h>
#include <foundation/core/ClosedGates.h>
#include <foundation/core/RecallGate.h>
#include <foundation/core/RecallSlots.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Id.h>
#include <foundation/core/Immortal.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/ProcessBarrier.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The barrier of a test on one thread, which acts between the close of a gate and the last step.
template <class Act>
[[nodiscard]] constexpr ::foundation::TestGateBarrier<Act> settle_after(Act act) noexcept {
    return ::foundation::TestGateBarrier<Act>{::foundation::effects::testing::test(), std::move(act)};
}
constexpr auto kNoBarrier = settle_after([]() noexcept {});

// True when a recall holds the gate.  A gate that the question closes opens again at once.
[[nodiscard]] bool has_recall(core::RecallGate<>& gate) noexcept {
    return gate.try_close().match([](core::RecallGate<>::Closed /*closed*/) noexcept { return false; },
                                  []() noexcept { return true; });
}

struct NameTag final {};
using Name = core::Id<NameTag, std::uint32_t>;
using Slots = core::RecallSlots<Name, 4>;

[[nodiscard]] Slots::Slot slot_of(std::size_t number) noexcept {
    return Slots::Slot::check(number).expect("a slot of the test");
}

void test_a_gate_lets_one_side_in() {
    core::RecallGate<> gate{};
    std::uint32_t runs = 0;
    auto const count = [&runs]() noexcept { ++runs; };
    CRUCIBLE_TEST_ASSERT(kTest, gate.own(count) && runs == 1);
    CRUCIBLE_TEST_ASSERT(kTest, gate.recall(kNoBarrier, count) && runs == 2);
    // The owner that comes during a recall finds a closed gate, and so does a second recall.
    CRUCIBLE_TEST_ASSERT(kTest, gate.recall(settle_after([&gate, &count]() noexcept {
                                                CRUCIBLE_FATAL_INVARIANT(!gate.own(count));
                                                CRUCIBLE_FATAL_INVARIANT(!gate.recall(kNoBarrier, count));
                                                CRUCIBLE_FATAL_INVARIANT(has_recall(gate));
                                            }),
                                            count));
    CRUCIBLE_TEST_ASSERT(kTest, runs == 3);
    // A recall that comes while the owner is inside does nothing, and opens the gate again.
    CRUCIBLE_TEST_ASSERT(
        kTest, gate.own([&gate, &count]() noexcept { CRUCIBLE_FATAL_INVARIANT(!gate.recall(kNoBarrier, count)); }));
    CRUCIBLE_TEST_ASSERT(kTest, runs == 3 && gate.own(count) && runs == 4);
    ::fixy::check::pass(kTest, "a gate lets the owner or one recall in\n");
}

void test_a_closed_gate_opens_at_its_end() {
    core::RecallGate<> gate{};
    std::uint32_t runs = 0;
    auto const count = [&runs]() noexcept { ++runs; };
    {
        auto const closed = gate.try_close().expect("no other recall runs");
        CRUCIBLE_TEST_ASSERT(kTest, !gate.own(count));
    }
    CRUCIBLE_TEST_ASSERT(kTest, gate.own(count) && runs == 1);
    CRUCIBLE_TEST_ASSERT(kTest,
                         kNoBarrier.settle(gate.try_close().expect("no other recall runs")).recall(count) && runs == 2);
    CRUCIBLE_TEST_ASSERT(kTest, gate.own(count) && runs == 3);
    {
        // The gate stays closed between its barrier and the last step.
        auto settled = kNoBarrier.settle(gate.try_close().expect("no other recall runs"));
        CRUCIBLE_TEST_ASSERT(kTest, !gate.own(count) && has_recall(gate));
        CRUCIBLE_TEST_ASSERT(kTest, std::move(settled).recall(count) && runs == 4);
    }

    // The closed gates of two owners.  The second owner is inside, so its body does not run.
    core::RecallGate<> second{};
    CRUCIBLE_TEST_ASSERT(kTest, second.own([&gate, &second, &count]() noexcept {
        auto [first_settled, second_settled] = kNoBarrier.settle(gate.try_close().expect("no other recall runs"),
                                                                 second.try_close().expect("no other recall runs"));
        CRUCIBLE_FATAL_INVARIANT(std::move(first_settled).recall(count));
        CRUCIBLE_FATAL_INVARIANT(!std::move(second_settled).recall(count));
    }));
    CRUCIBLE_TEST_ASSERT(kTest, runs == 5 && gate.own(count) && second.own(count) && runs == 7);
    ::fixy::check::pass(kTest, "a closed gate opens after its recall, and at its end\n");
}

void test_a_gate_of_a_lost_thread_opens() {
    core::RecallGate<> gate{};
    std::uint32_t runs = 0;
    auto const count = [&runs]() noexcept { ++runs; };
    // A recall that never ends its last step, as in the child of a fork beside it.
    auto const lost_recall = gate.try_close().expect("no other recall runs");
    CRUCIBLE_TEST_ASSERT(kTest, !gate.own(count));
    gate.open_after_fork();
    CRUCIBLE_TEST_ASSERT(kTest, gate.own(count) && runs == 1);
    // An owner that never leaves.
    CRUCIBLE_TEST_ASSERT(kTest, gate.own([&gate, &count]() noexcept {
        CRUCIBLE_FATAL_INVARIANT(!gate.recall(kNoBarrier, count));
        gate.open_after_fork();
        CRUCIBLE_FATAL_INVARIANT(gate.recall(kNoBarrier, count));
    }));
    CRUCIBLE_TEST_ASSERT(kTest, runs == 2);

    // A recall whose gate the repair opened runs no body, because the owner can be inside again.
    Slots slots{};
    CRUCIBLE_TEST_ASSERT(kTest, !slots.recall(settle_after([&slots]() noexcept {
                                                  CRUCIBLE_FATAL_INVARIANT(slots.put(slot_of(0), Name{1}).is_some());
                                                  slots.open_after_fork();
                                                  CRUCIBLE_FATAL_INVARIANT(slots.put(slot_of(0), Name{1}).is_none());
                                              }),
                                              [](Slots::Slot, Name) noexcept {}));
    CRUCIBLE_TEST_ASSERT(kTest, slots.take(slot_of(0)).expect("the slot is full") == Name{1});
    ::fixy::check::pass(kTest, "the repair of a child opens a gate that a lost thread held\n");
}

void test_an_owner_takes_its_gate_back() {
    core::RecallGate<> gate{};
    std::uint32_t uses = 0;
    std::uint32_t recalls = 0;
    auto const use = [&uses]() noexcept { ++uses; };
    auto const count_recall = [&recalls]() noexcept { ++recalls; };
    CRUCIBLE_TEST_ASSERT(kTest, !gate.take_back() && !gate.is_closed());
    // The owner comes while the recall waits for its barrier.  No other recall can close the gate before the
    // first one ends.
    CRUCIBLE_TEST_ASSERT(kTest, !gate.recall(settle_after([&gate, &use, &count_recall]() noexcept {
                                                 CRUCIBLE_FATAL_INVARIANT(gate.is_closed() && !gate.own(use));
                                                 CRUCIBLE_FATAL_INVARIANT(gate.take_back() && !gate.is_closed());
                                                 CRUCIBLE_FATAL_INVARIANT(gate.own(use) && !gate.take_back());
                                                 CRUCIBLE_FATAL_INVARIANT(has_recall(gate));
                                                 CRUCIBLE_FATAL_INVARIANT(!gate.recall(kNoBarrier, count_recall));
                                             }),
                                             count_recall));
    CRUCIBLE_TEST_ASSERT(kTest, uses == 1 && recalls == 0);
    // The body of a recall runs, so the gate stays with it.
    CRUCIBLE_TEST_ASSERT(kTest, gate.recall(kNoBarrier, [&gate, &use]() noexcept {
        CRUCIBLE_FATAL_INVARIANT(!gate.take_back() && gate.is_closed() && !gate.own(use));
    }));
    CRUCIBLE_TEST_ASSERT(kTest, gate.own(use) && uses == 2 && !gate.is_closed());
    ::fixy::check::pass(kTest, "an owner takes its gate back before the body of a recall\n");
}

void test_a_child_forgets_a_recall_of_its_parent() {
    core::RecallGate<> gate{};
    std::uint32_t uses = 0;
    auto const use = [&uses]() noexcept { ++uses; };
    CRUCIBLE_TEST_ASSERT(kTest, !gate.forget_recall_after_fork());
    // The parent forked between the close of its recall and the body, and then in the middle of the body.
    auto const lost_recall = gate.try_close().expect("no other recall runs");
    CRUCIBLE_TEST_ASSERT(kTest, !gate.forget_recall_after_fork() && gate.own(use));
    core::RecallGate<> second{};
    CRUCIBLE_TEST_ASSERT(kTest, second.recall(kNoBarrier, [&second, &use]() noexcept {
        CRUCIBLE_FATAL_INVARIANT(second.forget_recall_after_fork() && second.own(use));
    }));
    CRUCIBLE_TEST_ASSERT(kTest, uses == 2);
    ::fixy::check::pass(kTest, "a child forgets a recall of its parent, and learns if the body ran\n");
}

void test_an_owner_that_another_word_tells() {
    core::RecallGate<> gate{};
    std::uint32_t uses = 0;
    bool has_news = false;
    auto const ask = [&has_news]() noexcept { return has_news; };
    auto const use = [&uses]() noexcept { ++uses; };
    // With no news, the owner does not read the gate.
    CRUCIBLE_TEST_ASSERT(kTest, gate.own_unless(ask, use) && uses == 1);
    has_news = true;
    CRUCIBLE_TEST_ASSERT(kTest, !gate.own_unless(ask, use) && uses == 1);
    // The mark of the owner stands during the question and during the body, and not after them.
    has_news = false;
    CRUCIBLE_TEST_ASSERT(kTest, gate.own_unless(ask, [&gate, &use]() noexcept {
        CRUCIBLE_FATAL_INVARIANT(!gate.recall(kNoBarrier, use));
    }));
    CRUCIBLE_TEST_ASSERT(kTest, uses == 1 && gate.recall(kNoBarrier, use) && uses == 2);
    ::fixy::check::pass(kTest, "an owner reads another word in place of the gate\n");
}

void test_a_value_has_one_holder() {
    Slots slots{};
    CRUCIBLE_TEST_ASSERT(kTest, slots.take(slot_of(0)).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, slots.put(slot_of(0), Name{7}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, slots.put(slot_of(0), Name{8}).expect("a full slot gives it back") == Name{8});
    CRUCIBLE_TEST_ASSERT(kTest, slots.look(slot_of(0)).expect("the slot is full") == Name{7});
    slots.ask(slot_of(0));
    CRUCIBLE_TEST_ASSERT(kTest, slots.take(slot_of(0)).expect("the slot is full") == Name{7});
    CRUCIBLE_TEST_ASSERT(kTest, slots.take(slot_of(0)).is_none());

    CRUCIBLE_TEST_ASSERT(kTest, slots.try_fill(slot_of(1), Name{1}) && !slots.try_fill(slot_of(1), Name{2}));
    CRUCIBLE_TEST_ASSERT(kTest, slots.put(slot_of(3), Name{3}).is_none());
    std::uint32_t recalled = 0;
    CRUCIBLE_TEST_ASSERT(kTest, slots.recall(settle_after([&slots]() noexcept {
                                                 CRUCIBLE_FATAL_INVARIANT(slots.take(slot_of(1)).is_none());
                                                 CRUCIBLE_FATAL_INVARIANT(slots.put(slot_of(2), Name{9}).is_some());
                                             }),
                                             [&recalled](Slots::Slot slot, Name name) noexcept {
                                                 CRUCIBLE_FATAL_INVARIANT(slot.raw() == name.raw());
                                                 recalled += name.raw();
                                             }));
    CRUCIBLE_TEST_ASSERT(kTest, recalled == 4 && slots.take(slot_of(1)).is_none() && slots.take(slot_of(3)).is_none());
    ::fixy::check::pass(kTest, "a value of a slot goes to the owner or to the recall\n");
}

constexpr std::uint32_t kLaps = 200000;

// A value of a slot, and plain state behind a gate.  Each side counts its own bodies.
struct Shared final {
    core::RecallSlots<Name, 1> slots{};
    core::RecallGate<> gate{};
    std::uint64_t bodies = 0;
    ::fixy::Atomic<bool> has_ended{false};
    ::fixy::Atomic<std::uint64_t> owner_bodies{0};
    ::fixy::Atomic<std::uint64_t> recall_bodies{0};
    ::fixy::Atomic<std::uint64_t> put_values{0};
    ::fixy::Atomic<std::uint64_t> taken_values{0};
    ::fixy::Atomic<std::uint64_t> recalled_values{0};
};

template <::foundation::brand::IsBrand Brand>
struct OwnerThread {
    ::fixy::Ref<Shared, Brand> shared;

    void operator()() const noexcept {
        Shared& state = *shared;
        std::uint64_t bodies = 0;
        std::uint64_t put = 0;
        std::uint64_t taken = 0;
        for (std::uint32_t lap = 0; lap < kLaps; ++lap) {
            if (state.gate.own([&state]() noexcept { ++state.bodies; })) ++bodies;
            if (state.slots.put(::fixy::index<0>(), Name{lap}).is_none()) ++put;
            if (state.slots.take(::fixy::index<0>()).is_some()) ++taken;
        }
        state.owner_bodies.store_release(bodies);
        state.put_values.store_release(put);
        state.taken_values.store_release(taken);
        state.has_ended.store_release(true);
    }
};

template <::foundation::brand::IsBrand Brand>
struct RecallThread {
    ::fixy::Ref<Shared, Brand> shared;
    ::foundation::os::ProcessBarrier process;

    void operator()() const noexcept {
        Shared& state = *shared;
        std::uint64_t bodies = 0;
        std::uint64_t values = 0;
        while (!state.has_ended.load_acquire()) {
            if (state.gate.recall(process, [&state]() noexcept { ++state.bodies; })) ++bodies;
            static_cast<void>(
                state.slots.recall(process, [&values](auto /*slot*/, Name /*name*/) noexcept { ++values; }));
        }
        state.recall_bodies.store_release(bodies);
        state.recalled_values.store_release(values);
    }
};

// One walk over a list of gates runs one barrier, and it gives each gate with its value in the order
// of the list.  An owner that is inside keeps its state.
void test_one_barrier_serves_a_list_of_gates() {
    core::RecallGate<> first{};
    core::RecallGate<> second{};
    core::RecallGate<> third{};
    std::uint32_t runs = 0;
    auto const count = [&runs]() noexcept { ++runs; };
    std::uint32_t barriers = 0;
    std::uint32_t order = 0;
    CRUCIBLE_TEST_ASSERT(kTest, second.own([&]() noexcept {
        core::ClosedGates<std::uint32_t, 3> gates{};
        gates.append(1, first.try_close().expect("no other recall runs"));
        gates.append(2, second.try_close().expect("no other recall runs"));
        CRUCIBLE_FATAL_INVARIANT(gates.size() == 2 && !gates.is_full());
        gates.append(3, third.try_close().expect("no other recall runs"));
        CRUCIBLE_FATAL_INVARIANT(gates.is_full() && !first.own(count) && has_recall(third));
        std::move(gates).settle_each(settle_after([&barriers, &first]() noexcept {
                                         ++barriers;
                                         CRUCIBLE_FATAL_INVARIANT(first.is_closed());
                                     }),
                                     [&](std::uint32_t name, core::SettledGate<core::RecallGate<>> settled) noexcept {
                                         order = order * 10 + name;
                                         // The third gate opens with no last step.
                                         if (name == 3) return std::move(settled).open();
                                         CRUCIBLE_FATAL_INVARIANT(std::move(settled).recall(count) == (name == 1));
                                     });
    }));
    CRUCIBLE_TEST_ASSERT(kTest, barriers == 1 && order == 123 && runs == 1);
    CRUCIBLE_TEST_ASSERT(kTest, first.own(count) && second.own(count) && third.own(count) && runs == 4);
    ::fixy::check::pass(kTest, "one barrier serves a list of gates\n");
}

// A list that runs no barrier opens its gates, also at its end.
void test_a_list_with_no_barrier_opens_its_gates() {
    core::RecallGate<> first{};
    core::RecallGate<> second{};
    std::uint32_t runs = 0;
    auto const count = [&runs]() noexcept { ++runs; };
    core::ClosedGates<std::uint32_t, 2> gates{};
    gates.append(1, first.try_close().expect("no other recall runs"));
    gates.append(2, second.try_close().expect("no other recall runs"));
    CRUCIBLE_TEST_ASSERT(kTest, !first.own(count) && !second.own(count));
    std::move(gates).open_each();
    CRUCIBLE_TEST_ASSERT(kTest, first.own(count) && second.own(count) && runs == 2);
    ::fixy::check::pass(kTest, "a list with no barrier opens its gates\n");
}

// The barrier of the process settles one closed gate or some of them.
void test_the_process_barrier_settles(::foundation::os::ProcessBarrier process) {
    core::RecallGate<> gate{};
    core::RecallGate<> second{};
    std::uint32_t runs = 0;
    auto const count = [&runs]() noexcept { ++runs; };
    CRUCIBLE_TEST_ASSERT(kTest, gate.recall(process, count) && runs == 1);
    CRUCIBLE_TEST_ASSERT(kTest, process.try_settle(gate.try_close().expect("no other recall runs"))
                                        .expect("no filter refuses the barrier")
                                        .recall(count)
                                    && runs == 2);
    {
        auto [first_settled, second_settled] = process.settle(gate.try_close().expect("no other recall runs"),
                                                              second.try_close().expect("no other recall runs"));
        bool const has_run = std::move(first_settled).recall(count);
        bool const has_run_second = std::move(second_settled).recall(count);
        CRUCIBLE_TEST_ASSERT(kTest, has_run && has_run_second);
    }
    CRUCIBLE_TEST_ASSERT(kTest, runs == 4 && gate.own(count) && second.own(count) && runs == 6);
    {
        core::ClosedGates<std::uint32_t, 2> gates{};
        gates.append(1, gate.try_close().expect("no other recall runs"));
        gates.append(2, second.try_close().expect("no other recall runs"));
        bool const has_run = std::move(gates).try_settle_each(
            process, [&count](std::uint32_t, core::SettledGate<core::RecallGate<>> settled) noexcept {
                CRUCIBLE_FATAL_INVARIANT(std::move(settled).recall(count));
            });
        CRUCIBLE_TEST_ASSERT(kTest, has_run && runs == 8);
    }
    ::fixy::check::pass(kTest, "the barrier of the process settles closed gates\n");
}

// The owner runs a fence, so the recall runs the same fence and no barrier of the process.
void test_the_fence_of_the_processor_settles() {
    core::RecallGate<core::ProcessorLight> gate{};
    std::uint32_t runs = 0;
    auto const count = [&runs]() noexcept { ++runs; };
    CRUCIBLE_TEST_ASSERT(kTest, gate.own(count) && gate.recall(core::ProcessorFence{}, count) && runs == 2);
    CRUCIBLE_TEST_ASSERT(kTest, gate.own([&gate, &count]() noexcept {
        CRUCIBLE_FATAL_INVARIANT(!gate.recall(core::ProcessorFence{}, count));
    }));
    CRUCIBLE_TEST_ASSERT(kTest, runs == 2 && gate.own(count));
    ::fixy::check::pass(kTest, "the fence of the processor settles a gate whose owner runs it too\n");
}

// The owner runs a barrier of the compiler alone, so the recall needs the barrier of the
// process.
void test_an_owner_beside_a_recall(::foundation::os::ProcessBarrier process) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    core::Immortal<Shared> held{};
    auto const shared = held.fill();
    OwnerThread owner{shared};
    RecallThread recall{shared, process};
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "an owner and a recall share one gate on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(owner), std::move(recall))
        .expect("the host starts the two threads of the test");
    Shared const& state = *shared;
    CRUCIBLE_TEST_ASSERT(kTest, state.bodies == state.owner_bodies.load_acquire() + state.recall_bodies.load_acquire());
    // Each value that went into the slot came out one time, or it still stands there.
    std::uint64_t const left = state.slots.look(::fixy::index<0>()).is_some() ? 1 : 0;
    CRUCIBLE_TEST_ASSERT(kTest, state.put_values.load_acquire()
                                    == state.taken_values.load_acquire() + state.recalled_values.load_acquire() + left);
    ::fixy::check::pass(kTest, "an owner and a recall change one state in turns ({} recalls, {} values)\n",
                        state.recall_bodies.load_acquire(), state.recalled_values.load_acquire());
}

}  // namespace

int main() {
    test_a_gate_lets_one_side_in();
    test_a_closed_gate_opens_at_its_end();
    test_a_gate_of_a_lost_thread_opens();
    test_an_owner_takes_its_gate_back();
    test_a_child_forgets_a_recall_of_its_parent();
    test_an_owner_that_another_word_tells();
    test_a_value_has_one_holder();
    test_the_fence_of_the_processor_settles();
    test_one_barrier_serves_a_list_of_gates();
    test_a_list_with_no_barrier_opens_its_gates();
    ::foundation::os::register_process_barrier().match(
        [](::foundation::os::ProcessBarrier process) noexcept {
            test_the_process_barrier_settles(process);
            test_an_owner_beside_a_recall(process);
        },
        [](::foundation::os::Errno) noexcept {
            ::fixy::check::pass(kTest, "the host refuses the barrier of the process, so no two threads run\n");
        });
    return 0;
}
