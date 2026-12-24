// The gate of foundation/core/RecallGate.h and the slots of foundation/core/RecallSlots.h
// in each execution of some small programs.
//
// The state behind a gate is one plain word.  The owner and a second thread both change it,
// so two bodies at one time are a data race, and a body that did not see the last change
// counts wrong.  The slots hold the number of a plain word.  Whoever gets a number writes
// the word, so a number with two holders is a data race.
//
// The search has no barrier of the process.  Both sides of the fence are here a fence with
// the sequentially consistent order, which gives the same promise.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/core/AtomicWord.h>
#include <foundation/core/Id.h>
#include <foundation/core/RecallGate.h>
#include <foundation/core/RecallSlots.h>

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

struct SearchedLight final {
    static void run() noexcept { core::fence_seq_cst(); }
};
struct NoLight final {
    static void run() noexcept {}
};
template <Missing Side>
using LightOf = std::conditional_t<Side == Missing::light_side, NoLight, SearchedLight>;

template <Missing Side>
void run_barrier() noexcept {
    if constexpr (Side != Missing::heavy_side) core::fence_seq_cst();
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
        [&]() noexcept { recalled += gate.recall(run_barrier<Side>, [&count]() noexcept { ++count; }) ? 1U : 0U; });
    run.require(count == owned + recalled, "a body did not see the last change of the state");
}

// Two threads recall one gate beside its owner.
void run_two_recalls(model::Run run) noexcept {
    core::RecallGate<SearchedLight> gate{};
    std::uint32_t count = 0;
    std::uint32_t owned = 0;
    ::fixy::FixedArray<std::uint32_t, 2> recalled{};
    auto const recall = [&gate, &count]() noexcept {
        return gate.recall(run_barrier<Missing::nothing>, [&count]() noexcept { ++count; }) ? 1U : 0U;
    };
    run.threads([&]() noexcept { owned += gate.own([&count]() noexcept { ++count; }) ? 1U : 0U; },
                [&]() noexcept { recalled.set(::fixy::index<0>(), recall()); },
                [&]() noexcept { recalled.set(::fixy::index<1>(), recall()); });
    run.require(count == owned + recalled.at(::fixy::index<0>()) + recalled.at(::fixy::index<1>()),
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
                    auto closed_first = first.try_close();
                    auto closed_second = second.try_close();
                    run_barrier<Side>();
                    auto const count = [&counts](::fixy::Index<2> place) noexcept {
                        return [&counts, place]() noexcept { counts.set(place, counts.at(place) + 1); };
                    };
                    if (std::move(closed_first).expect("one recall").recall(count(::fixy::index<0>()))) ++recalled;
                    if (std::move(closed_second).expect("one recall").recall(count(::fixy::index<1>()))) ++recalled;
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
            static_cast<void>(slots.recall(run_barrier<Side>, [&](auto /*slot*/, Name /*name*/) noexcept {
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
            static_cast<void>(slots.recall(run_barrier<Side>, [&](auto /*slot*/, Name /*name*/) noexcept {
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
                                      "has_closed_: read-modify-write acq_rel: acquire, release, relaxed\n"};

}  // namespace

int main() {
    expect_success("a plain state", run_plain_state<2>);
    expect_success("two recalls", run_two_recalls);
    expect_success("one barrier for two gates", run_one_barrier<>, kLimits);
    expect_success("a slot of its owner", run_owner_slot<2>);
    expect_success("a slot of a filler", run_filled_slot<>);
    expect_failure("an owner with no light side", "a data race", run_plain_state<1, Missing::light_side>);
    expect_failure("a recall with no heavy side", "a data race", run_plain_state<1, Missing::heavy_side>);
    expect_failure("two gates with no barrier", "a data race", run_one_barrier<Missing::heavy_side>);
    // The owner and the recall both hold the number, and the next lap of the owner writes its
    // word.
    expect_failure("a slot with no light side", "a data race", run_owner_slot<2, Missing::light_side>);
    expect_failure("a slot with no heavy side", "a data race", run_owner_slot<2, Missing::heavy_side>);
    expect_orders("RecallGate.h", kQuestions, run_owner_slot<2>);
    expect_orders("RecallGate.h", kQuestions, run_two_recalls);
    return 0;
}
