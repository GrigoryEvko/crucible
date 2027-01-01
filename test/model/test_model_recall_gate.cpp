// The gate of foundation/core/RecallGate.h and the slots of foundation/core/RecallSlots.h
// in each execution of some small programs.
//
// The state behind a gate is one plain word.  The owner and a second thread both change it,
// so two bodies at one time are a data race, and a body that did not see the last change
// counts wrong.  The slots hold the number of a plain word.  Whoever gets a number writes
// the word, so a number with two holders is a data race.
//
// The search has no barrier of the process.  Both sides of the fence are here the fence of the
// processor (ProcessorLight and ProcessorFence), which gives the same promise.  A wrong form
// leaves one of the two out.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/RecallGateTesting.h>
#include <foundation/core/AtomicWord.h>
#include <foundation/core/ClosedGates.h>
#include <foundation/core/Id.h>
#include <foundation/core/RecallGate.h>
#include <foundation/core/RecallSlots.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace model = crucible::test::model;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;

// The side of the fence that a wrong form leaves out.
enum class Missing : std::uint8_t {
    nothing,
    light_side,
    heavy_side,
};

struct NoLight final {
    static void run() noexcept {}
};
template <Missing Side>
using LightOf = std::conditional_t<Side == Missing::light_side, NoLight, core::ProcessorLight>;

// The barrier of a recall.  ProcessorFence takes no gate whose owner runs no fence, so a wrong form needs the
// barrier of a test.
constexpr core::ProcessorFence kFence{};
template <Missing Side>
[[nodiscard]] constexpr auto barrier_of() noexcept {
    if constexpr (Side == Missing::nothing) {
        return kFence;
    } else {
        return ::foundation::TestGateBarrier{::foundation::effects::testing::test(), []() noexcept {
                                                 if constexpr (Side != Missing::heavy_side) core::fence_seq_cst();
                                             }};
    }
}

// The owner and a second thread count in one plain word.
template <std::uint32_t Uses, Missing Side = Missing::nothing>
void run_plain_state(model::Run run) noexcept {
    core::RecallGate<LightOf<Side>> gate{};
    std::uint32_t count = 0;
    std::uint32_t owned = 0;
    std::uint32_t recalled = 0;
    run.threads(
        [&]() noexcept {
            for (std::uint32_t use = 0; use < Uses; ++use)
                owned += gate.own([&count]() noexcept { ++count; }) ? 1U : 0U;
        },
        [&]() noexcept { recalled += gate.recall(barrier_of<Side>(), [&count]() noexcept { ++count; }) ? 1U : 0U; });
    run.require(count == owned + recalled, "a body did not see the last change of the state");
}

// An owner that needs the state waits for the end of a recall, and then it uses the state.  So
// each use of it runs one time, and the wait ends.
void run_waiting_owner(model::Run run) noexcept {
    core::RecallGate<core::ProcessorLight> gate{};
    std::uint32_t count = 0;
    std::uint32_t recalled = 0;
    run.threads(
        [&]() noexcept {
            for (std::uint32_t use = 0; use < 2; ++use) {
                while (!gate.own([&count]() noexcept { ++count; })) {
                    while (gate.is_closed())
                        CRUCIBLE_SPIN_PAUSE;
                }
            }
        },
        [&]() noexcept { recalled += gate.recall(kFence, [&count]() noexcept { ++count; }) ? 1U : 0U; });
    run.require(count == 2 + recalled, "an owner that waited lost a use of the state");
}

// An owner that takes the gate back before it waits.  Each use runs, and a recall whose gate went back runs
// no body.  Two threads recall, so a second recall can come between the take back and the end of the first one.
void run_owner_that_takes_back(model::Run run) noexcept {
    core::RecallGate<core::ProcessorLight> gate{};
    std::uint32_t count = 0;
    core::FixedArray<std::uint32_t, 2> recalled{};
    auto const recall = [&gate, &count, &recalled](::fixy::Index<2> thread) noexcept {
        if (gate.recall(kFence, [&count]() noexcept { ++count; })) recalled.set(thread, 1);
    };
    run.threads(
        [&]() noexcept {
            while (!gate.own([&count]() noexcept { ++count; })) {
                if (gate.take_back()) continue;
                while (gate.is_closed())
                    CRUCIBLE_SPIN_PAUSE;
            }
        },
        [&]() noexcept { recall(::fixy::index<0>()); }, [&]() noexcept { recall(::fixy::index<1>()); });
    run.require(count == 1 + recalled.at(::fixy::index<0>()) + recalled.at(::fixy::index<1>()),
                "a gate that went back lost a change of the state");
}

// An owner that reads another word in place of the gate.  The second thread changes the word, and then it
// recalls.  Its body leaves the state alone when the owner learned the change.  The owner tells what it
// learned inside own alone.
enum class Told : std::uint8_t {
    both_rules,
    // The second thread asks before it closes the gate, and not in the body.
    old_answer,
    // The second thread changes the word after its recall, so the owner can miss both.
    word_after_the_recall,
};
template <Told Rules>
void run_told_owner(model::Run run) noexcept {
    core::RecallGate<core::ProcessorLight> gate{};
    core::Atomic<std::uint32_t> word{0};
    core::Atomic<std::uint32_t> learned{0};
    std::uint32_t count = 0;
    std::uint32_t recalled = 0;
    run.threads(
        [&]() noexcept {
            std::uint32_t known = 0;
            for (std::uint32_t use = 0; use < 2; ++use) {
                while (!gate.own_unless([&word, &known]() noexcept { return word.load_acquire() != known; },
                                        [&count]() noexcept { ++count; })) {
                    auto const learn = [&word, &learned, &known]() noexcept {
                        known = word.load_acquire();
                        learned.store_release(known);
                    };
                    while (!gate.own(learn)) {
                        while (gate.is_closed())
                            CRUCIBLE_SPIN_PAUSE;
                    }
                }
            }
        },
        [&]() noexcept {
            if constexpr (Rules != Told::word_after_the_recall) word.store_release(1);
            bool const was_unknown = learned.load_acquire() == 0;
            static_cast<void>(gate.recall(kFence, [&]() noexcept {
                bool const is_unknown = Rules == Told::old_answer ? was_unknown : learned.load_acquire() == 0;
                if (!is_unknown) return;
                ++count;
                ++recalled;
            }));
            if constexpr (Rules == Told::word_after_the_recall) word.store_release(1);
        });
    run.require(count == 2 + recalled, "an owner that another word tells lost a use of the state");
}

// The whole protocol of a purger and an owner that rests (the visits of foundation/alloc/HeapState.h).  The purger
// changes the word at each flip, and it recalls the gate when the last look of the owner is two flips old.  So it can
// recall two times.  The owner uses the state, and with news it looks inside own.  It takes a closed gate back, and it
// waits only for a body that runs.
enum class LastUse : std::uint8_t {
    // Each use of the state stands inside own_unless.
    inside_the_gate,
    // The owner uses the state one more time after own_unless, as a search for a spare envelope behind the gate does.
    behind_the_gate,
};
template <std::uint32_t Flips, std::uint32_t Uses, LastUse Last>
void run_resting_owner(model::Run run) noexcept {
    core::RecallGate<core::ProcessorLight> gate{};
    core::Atomic<std::uint32_t> epoch{0};
    core::Atomic<std::uint32_t> looked{0};
    std::uint32_t count = 0;
    std::uint32_t visited = 0;
    run.threads(
        [&]() noexcept {
            std::uint32_t seen = 0;
            auto const look = [&epoch, &looked, &seen]() noexcept {
                seen = epoch.load_acquire();
                looked.store_release(seen);
            };
            for (std::uint32_t use = 0; use < Uses; ++use) {
                while (!gate.own_unless([&epoch, &seen]() noexcept { return epoch.load_acquire() != seen; },
                                        [&count]() noexcept { ++count; })) {
                    while (!gate.own(look)) {
                        if (gate.take_back()) continue;
                        while (gate.is_closed())
                            CRUCIBLE_SPIN_PAUSE;
                    }
                }
                if constexpr (Last == LastUse::behind_the_gate) ++count;
            }
        },
        [&]() noexcept {
            for (std::uint32_t flip = 1; flip <= Flips; ++flip) {
                epoch.store_release(flip);
                std::uint32_t const rest = looked.load_acquire();
                if (flip - rest < 2) continue;
                static_cast<void>(gate.recall(kFence, [&]() noexcept {
                    if (looked.load_acquire() != rest) return;
                    ++count;
                    ++visited;
                }));
            }
        });
    constexpr std::uint32_t kUses = Last == LastUse::inside_the_gate ? Uses : 2 * Uses;
    run.require(count == kUses + visited, "an owner that rests lost a use of the state");
}

// The same purger with flips that the owner does not hear of (FlipNews of foundation/alloc/Purge.h).  They change no word,
// so an awake owner passes the gate after them.  The purger flips two times in silence.  Then it tells a period, and then
// it asks the owner at a flip.  The word and the rest count both kinds of news, and a page step counts the asked flip alone.
enum class RestCount : std::uint8_t {
    // A rest counts the news.
    all_news,
    // A rest counts each flip.
    each_flip,
};
template <RestCount Count>
void run_owner_beside_quiet_flips(model::Run run) noexcept {
    core::RecallGate<core::ProcessorLight> gate{};
    core::Atomic<std::uint32_t> told{0};
    core::Atomic<std::uint32_t> asked{0};
    core::Atomic<std::uint32_t> looked{0};
    std::uint32_t count = 0;
    std::uint32_t visited = 0;
    std::uint32_t steps = 0;
    run.threads(
        [&]() noexcept {
            std::uint32_t seen = 0;
            auto const look = [&]() noexcept {
                seen = told.load_acquire();
                looked.store_release(seen);
                steps = asked.load_acquire();
                run.require(seen != 2 || steps == 1, "an owner heard of an asked flip and makes no step");
            };
            while (!gate.own_unless([&told, &seen]() noexcept { return told.load_acquire() != seen; },
                                    [&count]() noexcept { ++count; })) {
                while (!gate.own(look)) {
                    if (gate.take_back()) continue;
                    while (gate.is_closed())
                        CRUCIBLE_SPIN_PAUSE;
                }
            }
        },
        [&]() noexcept {
            for (std::uint32_t flip = 1; flip <= 4; ++flip) {
                if (flip == 4) asked.store_release(1);
                if (flip > 2) told.store_release(flip - 2);
                std::uint32_t const now = Count == RestCount::all_news ? told.load_acquire() : flip;
                std::uint32_t const rest = looked.load_acquire();
                if (now - rest < 2) continue;
                static_cast<void>(gate.recall(kFence, [&]() noexcept {
                    if (looked.load_acquire() != rest) return;
                    ++count;
                    ++visited;
                }));
            }
        });
    run.require(count == 1 + visited, "an owner beside quiet flips lost a use of the state");
    run.require(steps <= 1, "an owner makes a step for a period");
}

// A rest that lasts for a whole turn of the word.  Here the word has one bit, so it is the same again after a period and
// an asked flip, and the owner passes a closed gate.  The purger reads the word that the owner keeps inside the gate, and
// it leaves the state alone when that word is the present one.
enum class WholeTurn : std::uint8_t {
    leaves_the_state,
    uses_the_state,
    // The purger compares the word of the owner with the count of the asked flips.
    reads_the_asked_count,
};
template <WholeTurn Form>
void run_owner_after_a_whole_turn(model::Run run) noexcept {
    core::RecallGate<core::ProcessorLight> gate{};
    core::Atomic<std::uint32_t> word{0};
    core::Atomic<std::uint32_t> looked{0};
    std::uint32_t seen = 0;
    std::uint32_t count = 0;
    std::uint32_t visited = 0;
    run.threads(
        [&]() noexcept {
            auto const look = [&word, &looked, &seen]() noexcept {
                seen = word.load_acquire();
                looked.store_release(1);
            };
            while (!gate.own_unless([&word, &seen]() noexcept { return word.load_acquire() != seen; },
                                    [&count]() noexcept { ++count; })) {
                while (!gate.own(look)) {
                    if (gate.take_back()) continue;
                    while (gate.is_closed())
                        CRUCIBLE_SPIN_PAUSE;
                }
            }
        },
        [&]() noexcept {
            for (std::uint32_t flip = 1; flip <= 3; ++flip) {
                word.store_release(flip % 2);
                if (flip < 2) continue;
                // The second of the news is the asked flip.
                constexpr std::uint32_t kAsked = 1;
                static_cast<void>(gate.recall(kFence, [&]() noexcept {
                    if (looked.load_acquire() != 0) return;
                    if (Form == WholeTurn::leaves_the_state && seen == flip % 2) return;
                    if (Form == WholeTurn::reads_the_asked_count && seen == kAsked % 2) return;
                    ++count;
                    ++visited;
                }));
            }
        });
    run.require(count == 1 + visited, "an owner lost a use of the state after a whole turn of the word");
}

// The repair of a child of a fork.  The thread that forked makes a word live, and from then on a purger of the child
// recalls the gate.  A recall of the parent can stand in the gate, and nobody ends it but that thread.
enum class ParentRecall : std::uint8_t {
    none,
    closed_the_gate,
    // The fork stopped the parent in the middle of its body, so the repair changes the state.
    ran_a_body,
};
enum class Repair : std::uint8_t {
    // The thread forgets a recall of the parent and repairs the state before it writes the live word.
    before_the_word,
    // It does both behind the live word, so it can end a recall of the child, and it meets one in the state.
    behind_the_word,
};
template <ParentRecall Parent, Repair Form>
void run_child_of_a_fork(model::Run run) noexcept {
    using Gate = core::RecallGate<core::ProcessorLight>;
    Gate gate{};
    core::Atomic<std::uint32_t> live{0};
    std::uint32_t count = 0;
    std::uint32_t visited = 0;
    auto const run_child = [&]() noexcept {
        run.threads(
            [&]() noexcept {
                if constexpr (Form == Repair::behind_the_word) live.store_release(1);
                // The repair of a body that ran in the parent changes the state.
                if (gate.forget_recall_after_fork()) count = 0;
                if constexpr (Form == Repair::before_the_word) live.store_release(1);
                while (!gate.own([&count]() noexcept { ++count; })) {
                    if (gate.take_back()) continue;
                    while (gate.is_closed())
                        CRUCIBLE_SPIN_PAUSE;
                }
            },
            [&]() noexcept {
                if (live.load_acquire() == 0) return;
                static_cast<void>(gate.recall(kFence, [&]() noexcept {
                    ++count;
                    ++visited;
                }));
            });
        run.require(count == 1 + visited, "a repair of a child lost a use of the state");
    };
    if constexpr (Parent == ParentRecall::ran_a_body) {
        // The child lives inside of the body, so it finds the mark of a body that runs.
        run.require(gate.recall(kFence, run_child), "the parent ran no body");
    } else if constexpr (Parent == ParentRecall::closed_the_gate) {
        // The recall of the parent has no last step here, and its end comes after each thread of the program.
        Gate::Closed const parent = gate.try_close().expect("no other recall runs");
        run_child();
    } else {
        run_child();
    }
}

// Two threads recall one gate beside its owner.
void run_two_recalls(model::Run run) noexcept {
    core::RecallGate<core::ProcessorLight> gate{};
    std::uint32_t count = 0;
    std::uint32_t owned = 0;
    ::fixy::FixedArray<std::uint32_t, 2> recalled{};
    auto const recall = [&gate, &count]() noexcept {
        return gate.recall(kFence, [&count]() noexcept { ++count; }) ? 1U : 0U;
    };
    run.threads([&]() noexcept { owned += gate.own([&count]() noexcept { ++count; }) ? 1U : 0U; },
                [&]() noexcept { recalled.set(::fixy::index<0>(), recall()); },
                [&]() noexcept { recalled.set(::fixy::index<1>(), recall()); });
    run.require(count == owned + recalled.at(::fixy::index<0>()) + recalled.at(::fixy::index<1>()),
                "a body did not see the last change of the state");
}

// One barrier for a list of closed gates.  The list holds the gates of the owners that no other recall holds, each with
// the place of its owner.
template <Missing Side = Missing::nothing>
void run_list_of_gates(model::Run run) noexcept {
    using Gate = core::RecallGate<LightOf<Side>>;
    ::fixy::FixedArray<std::uint32_t, 2> counts{};
    ::fixy::FixedArray<std::uint32_t, 2> uses{};
    Gate first{};
    Gate second{};
    auto const use = [&counts, &uses](Gate& gate, ::fixy::Index<2> place) noexcept {
        if (gate.own([&counts, place]() noexcept { counts.set(place, counts.at(place) + 1); }))
            uses.set(place, uses.at(place) + 1);
    };
    std::uint32_t recalled = 0;
    run.threads([&]() noexcept { use(first, ::fixy::index<0>()); }, [&]() noexcept { use(second, ::fixy::index<1>()); },
                [&]() noexcept {
                    core::ClosedGates<std::uint32_t, 2, Gate> gates{};
                    gates.append(0, first.try_close().expect("one recall"));
                    gates.append(1, second.try_close().expect("one recall"));
                    std::move(gates).settle_each(
                        barrier_of<Side>(),
                        [&counts, &recalled](std::uint32_t owner, core::SettledGate<Gate> settled) noexcept {
                            ::fixy::Index<2> const place = ::fixy::Index<2>::check(owner).expect("two owners");
                            if (std::move(settled).recall(
                                    [&counts, place]() noexcept { counts.set(place, counts.at(place) + 1); }))
                                ++recalled;
                        });
                });
    run.require(counts.at(::fixy::index<0>()) + counts.at(::fixy::index<1>())
                    == uses.at(::fixy::index<0>()) + uses.at(::fixy::index<1>()) + recalled,
                "a body did not see the last change of the state");
}

// One barrier for the closed gates of two owners.
template <Missing Side = Missing::nothing>
void run_one_barrier(model::Run run) noexcept {
    using Gate = core::RecallGate<LightOf<Side>>;
    ::fixy::FixedArray<std::uint32_t, 2> counts{};
    ::fixy::FixedArray<std::uint32_t, 2> uses{};
    Gate first{};
    Gate second{};
    auto const use = [&counts, &uses](Gate& gate, ::fixy::Index<2> place) noexcept {
        if (gate.own([&counts, place]() noexcept { counts.set(place, counts.at(place) + 1); }))
            uses.set(place, uses.at(place) + 1);
    };
    std::uint32_t recalled = 0;
    run.threads([&]() noexcept { use(first, ::fixy::index<0>()); }, [&]() noexcept { use(second, ::fixy::index<1>()); },
                [&]() noexcept {
                    auto [first_settled, second_settled] = barrier_of<Side>().settle(
                        first.try_close().expect("one recall"), second.try_close().expect("one recall"));
                    auto const count = [&counts](::fixy::Index<2> place) noexcept {
                        return [&counts, place]() noexcept { counts.set(place, counts.at(place) + 1); };
                    };
                    if (std::move(first_settled).recall(count(::fixy::index<0>()))) ++recalled;
                    if (std::move(second_settled).recall(count(::fixy::index<1>()))) ++recalled;
                });
    run.require(counts.at(::fixy::index<0>()) + counts.at(::fixy::index<1>())
                    == uses.at(::fixy::index<0>()) + uses.at(::fixy::index<1>()) + recalled,
                "a body did not see the last change of the state");
}

struct WordTag final {};
using Name = core::Id<WordTag, std::uint32_t>;

// An owner puts a number into its slot and takes it out again, and a second thread recalls
// the slot.  The number has one holder at each time.
template <std::uint32_t Laps, Missing Side = Missing::nothing>
void run_owner_slot(model::Run run) noexcept {
    core::RecallSlots<Name, 1, LightOf<Side>> slots{};
    std::uint32_t word = 0;
    std::uint32_t owned = 0;
    std::uint32_t recalled = 0;
    run.threads(
        [&]() noexcept {
            bool is_held = true;
            for (std::uint32_t lap = 0; lap < Laps && is_held; ++lap) {
                ++word;
                ++owned;
                // A closed gate gives the number back, so the owner keeps it.
                if (slots.put(::fixy::index<0>(), Name{0}).is_some()) continue;
                is_held = slots.take(::fixy::index<0>()).is_some();
            }
        },
        [&]() noexcept {
            static_cast<void>(slots.recall(barrier_of<Side>(), [&](auto /*slot*/, Name /*name*/) noexcept {
                ++word;
                ++recalled;
            }));
        });
    run.require(word == owned + recalled && recalled <= 1, "the word of a number has a wrong count");
}

// A second thread fills a slot and recalls it, while the owner takes from it.
template <Missing Side = Missing::nothing>
void run_filled_slot(model::Run run) noexcept {
    core::RecallSlots<Name, 1, LightOf<Side>> slots{};
    std::uint32_t word = 0;
    std::uint32_t taken = 0;
    std::uint32_t recalled = 0;
    run.threads(
        [&]() noexcept {
            for (std::uint32_t look = 0; look < 2; ++look) {
                if (slots.take(::fixy::index<0>()).is_none()) continue;
                ++word;
                ++taken;
            }
        },
        [&]() noexcept {
            ++word;
            run.require(slots.try_fill(::fixy::index<0>(), Name{0}), "a new slot is full");
            static_cast<void>(slots.recall(barrier_of<Side>(), [&](auto /*slot*/, Name /*name*/) noexcept {
                ++word;
                ++recalled;
            }));
        });
    run.require(word == 1 + taken + recalled && taken + recalled <= 1, "a value has two holders");
}

constexpr model::Limits kLimits{.preemptions = 2};

// The orders that the programs do not need.  The fence orders the first store of the owner
// and the exchange of a recall before the read of the other mark.  It also stands between
// the exchange and the state, so a second recall sees what the first one did.
constexpr ::fixy::TextView kQuestions{"own: store release: relaxed\n"
                                      "has_closed_: cas acq_rel: acquire, release, relaxed\n"
                                      "has_closed_: failed cas acquire: relaxed\n"
                                      "run_and_open_: cas acq_rel: acquire, release, relaxed\n"
                                      "run_and_open_: failed cas acquire: relaxed\n"};

}  // namespace

int main() {
    if (model::is_part_run("owners")) {
        expect_success("an owner that waits", run_waiting_owner);
        expect_success("an owner that takes the gate back", run_owner_that_takes_back, kLimits);
        expect_success("an owner that another word tells", run_told_owner<Told::both_rules>);
        expect_failure("a question before the close", "a data race", run_told_owner<Told::old_answer>);
        expect_failure("a word that changes after the recall", "a data race",
                       run_told_owner<Told::word_after_the_recall>);
        return 0;
    }
    if (model::is_part_run("rests")) {
        expect_success("an owner that rests for two flips", run_resting_owner<2, 2, LastUse::inside_the_gate>);
        // Three flips can bring two recalls.  One program has more uses, and the other one more switches, because both
        // together make a search of eight seconds.
        expect_success("two uses in three flips", run_resting_owner<3, 2, LastUse::inside_the_gate>, kLimits);
        expect_success("one use in three flips", run_resting_owner<3, 1, LastUse::inside_the_gate>,
                       model::Limits{.preemptions = 3});
        expect_failure("a use behind the gate", "a data race", run_resting_owner<2, 1, LastUse::behind_the_gate>);
        return 0;
    }
    if (model::is_part_run("quiet_flips")) {
        expect_success("an owner beside quiet flips, a period and an asked flip",
                       run_owner_beside_quiet_flips<RestCount::all_news>);
        expect_failure("a rest that counts each flip", "a data race",
                       run_owner_beside_quiet_flips<RestCount::each_flip>);
        expect_success("an owner after a whole turn of the word",
                       run_owner_after_a_whole_turn<WholeTurn::leaves_the_state>);
        expect_failure("a visit after a whole turn of the word", "a data race",
                       run_owner_after_a_whole_turn<WholeTurn::uses_the_state>);
        expect_failure("a gate that counts the asked flips alone", "a data race",
                       run_owner_after_a_whole_turn<WholeTurn::reads_the_asked_count>);
        return 0;
    }
    if (model::is_part_run("forks")) {
        expect_success("a child with no recall of its parent",
                       run_child_of_a_fork<ParentRecall::none, Repair::before_the_word>);
        expect_success("a child with a recall of its parent",
                       run_child_of_a_fork<ParentRecall::closed_the_gate, Repair::before_the_word>);
        expect_success("a child whose parent stopped in its body",
                       run_child_of_a_fork<ParentRecall::ran_a_body, Repair::before_the_word>);
        expect_failure("a repair that ends a recall of the child", "a data race",
                       run_child_of_a_fork<ParentRecall::none, Repair::behind_the_word>);
        expect_failure("a repair of the state beside a recall of the child", "a data race",
                       run_child_of_a_fork<ParentRecall::ran_a_body, Repair::behind_the_word>);
        return 0;
    }
    expect_success("a plain state", run_plain_state<2>);
    expect_success("two recalls", run_two_recalls);
    expect_success("one barrier for two gates", run_one_barrier<>, kLimits);
    expect_success("one barrier for a list of gates", run_list_of_gates<>, kLimits);
    expect_success("a slot of its owner", run_owner_slot<2>);
    expect_success("a slot of a filler", run_filled_slot<>);
    expect_failure("an owner with no light side", "a data race", run_plain_state<1, Missing::light_side>);
    expect_failure("a recall with no heavy side", "a data race", run_plain_state<1, Missing::heavy_side>);
    expect_failure("two gates with no barrier", "a data race", run_one_barrier<Missing::heavy_side>);
    expect_failure("a list of gates with no barrier", "a data race", run_list_of_gates<Missing::heavy_side>);
    // The owner and the recall both hold the number, and the next lap of the owner writes its
    // word.
    expect_failure("a slot with no light side", "a data race", run_owner_slot<2, Missing::light_side>);
    expect_failure("a slot with no heavy side", "a data race", run_owner_slot<2, Missing::heavy_side>);
    expect_orders("RecallGate.h", kQuestions, run_owner_slot<2>);
    expect_orders("RecallGate.h", kQuestions, run_two_recalls);
    return 0;
}
