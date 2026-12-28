// The differential test of the Choice family against the standard library.
// Random sequences of steps run on Option, Result and OneOf: build, assign,
// move, compare, match and the roads to a payload.  The same steps run on
// std::optional, std::expected and std::variant with the same payloads, and
// the std types are the oracle.  After each step, the test compares the
// state of each pair: the index of the active alternative and the payload.
// Each run of a property of fixy/check/Property.h draws a sequence of up to
// 64 steps, so a failure shrinks to a short sequence.
//
// The payloads are plain, so a move of a sum copies its bytes and the source
// keeps its value, as the move of the std type does.  The documented
// differences are tested as differences: value_or, expect and ok_or of a sum
// empty their source, and those of the std types do not.  The code that
// names a std type is in one opt-out region of the class ORACLE.

#include <fixy/Ctx.h>
#include <fixy/check/Property.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/OneOf.h>

#include "property_main.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <utility>
#include <variant>

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::err;
using ::foundation::core::FixedArray;
using ::foundation::core::Index;
using ::foundation::core::none;
using ::foundation::core::OneOf;
using ::foundation::core::Option;
using ::foundation::core::Result;
using ::foundation::core::View;

enum class Refusal : std::uint8_t {
    full,
    closed,
    gone,
};

// The number of sums of each kind, the most steps of one run, and the count
// of the runs of each property: about 20000 steps, at 32 steps in a run on
// average.
inline constexpr std::size_t kSlots = 4;
inline constexpr std::size_t kMaxSteps = 64;
inline constexpr std::uint64_t kRuns = 625;

using Maybe = Option<std::uint64_t>;
using Outcome = Result<std::uint32_t, Refusal>;
using Reading = OneOf<std::uint32_t, Refusal, std::uint16_t>;
using Slot = Index<kSlots>;

// The state of one sum: the index of its active alternative, and its payload
// as a word.  An empty Option has the index 0 and the payload 0.  A Result has
// the error at index 0 and the value at index 1, as std::expected tells with
// has_value().
struct State {
    std::size_t which = 0;
    std::uint64_t payload = 0;

    [[nodiscard]] friend constexpr bool operator==(State, State) noexcept = default;
};

[[nodiscard]] State state_of(Maybe const& maybe) noexcept {
    return maybe.match([](std::uint64_t const& value) noexcept { return State{1, value}; },
                       [] noexcept { return State{0, 0}; });
}

[[nodiscard]] State state_of(Outcome const& outcome) noexcept {
    return outcome.match([](std::uint32_t const& value) noexcept { return State{1, value}; },
                         [](Refusal const& refusal) noexcept { return State{0, static_cast<std::uint64_t>(refusal)}; });
}

[[nodiscard]] State state_of(Reading const& reading) noexcept {
    State const state =
        reading.match([](std::uint32_t const& word) noexcept { return State{0, word}; },
                      [](Refusal const& refusal) noexcept { return State{1, static_cast<std::uint64_t>(refusal)}; },
                      [](std::uint16_t const& half) noexcept { return State{2, half}; });
    CRUCIBLE_FATAL_INVARIANT(reading.which().raw() == state.which);
    return state;
}

[[nodiscard]] Maybe make_maybe(bool holds, std::uint64_t value) noexcept {
    if (!holds) return none;
    return Maybe::some(value);
}

[[nodiscard]] Outcome make_outcome(bool is_value, std::uint32_t value, Refusal refusal) noexcept {
    if (!is_value) return err(refusal);
    return value;
}

[[nodiscard]] Reading make_reading(std::size_t which, std::uint32_t word) noexcept {
    if (which == 0) return word;
    if (which == 1) return static_cast<Refusal>(word % 3u);
    return static_cast<std::uint16_t>(word);
}

// The draws of one step: the operation, two slots and the values.  The values
// come from a small range, so equal payloads occur often.
struct Step {
    std::uint64_t operation = 0;
    std::size_t target = 0;
    std::size_t source = 0;
    bool flag = false;
    std::uint32_t value = 0;
    std::size_t which = 0;
};

[[nodiscard]] Step draw_step(Draw& draw, std::uint64_t operations) noexcept {
    Step step{};
    step.operation = draw.integer<std::uint64_t>(0, operations - 1);
    step.target = draw.integer<std::size_t>(0, kSlots - 1);
    step.source = draw.integer<std::size_t>(0, kSlots - 1);
    step.flag = draw.boolean();
    step.value = draw.integer<std::uint32_t>(0, 3);
    step.which = draw.integer<std::size_t>(0, 2);
    return step;
}

// The steps of one run.  A run draws each of its steps before a frame opens,
// because a frame door refuses a body that holds the Draw.
using Steps = ::foundation::core::FixedList<Step, kMaxSteps>;

[[nodiscard]] Steps draw_steps(Draw& draw, std::uint64_t operations) noexcept {
    return draw.list<kMaxSteps>([operations](Draw& inner) noexcept { return draw_step(inner, operations); });
}

[[nodiscard]] Slot slot_at(std::size_t raw) noexcept { return Slot::check(raw).expect("the draw is below the count"); }

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[std-types-choice](enum-cast): the std types that the Choice family replaces give the state of each step")

using MaybeOracle = std::optional<std::uint64_t>;
using OutcomeOracle = std::expected<std::uint32_t, Refusal>;
using ReadingOracle = std::variant<std::uint32_t, Refusal, std::uint16_t>;

[[nodiscard]] State oracle_state(MaybeOracle const& maybe) noexcept {
    return maybe.has_value() ? State{1, *maybe} : State{0, 0};
}

[[nodiscard]] State oracle_state(OutcomeOracle const& outcome) noexcept {
    return outcome.has_value() ? State{1, *outcome} : State{0, static_cast<std::uint64_t>(outcome.error())};
}

[[nodiscard]] State oracle_state(ReadingOracle const& reading) noexcept {
    switch (reading.index()) {
        case 0:
            return State{0, std::get<0>(reading)};
        case 1:
            return State{1, static_cast<std::uint64_t>(std::get<1>(reading))};
        default:
            return State{2, std::get<2>(reading)};
    }
}

// The oracle of each sum, in the slot of the sum.
template <class Oracle>
struct Lane {
    std::array<Oracle, kSlots> oracles;

    // True when the state of each pair agrees.
    template <class Sums>
    [[nodiscard]] bool agrees(Sums const& sums) const noexcept {
        for (std::size_t raw = 0; raw < kSlots; ++raw) {
            if (state_of(sums.at(slot_at(raw))) != oracle_state(oracles.at(raw))) return false;
        }
        return true;
    }
};

// The property: each step of a sequence leaves each Option in the state of
// its std::optional.
void run_option_sequence(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(test, plan, "the steps of an Option agree with std::optional", RunCount{kRuns}, [](Draw& draw) noexcept {
        Steps const steps = draw_steps(draw, 9);
        auto slots = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<Maybe, kSlots>);
        Lane<MaybeOracle> lane{};
        for (Step const& step : steps) {
            bool is_agreed = true;
            slots.with_mut([&lane, &is_agreed, step](auto run) noexcept {
                View<Maybe const, kSlots> const sums = run.view();
                auto writer = run.get_mut(slot_at(step.target).raw()).expect("the slot is below the count");
                Maybe& target = *writer;
                MaybeOracle& oracle = lane.oracles.at(step.target);
                std::uint64_t const fallback = 100 + step.value;
                switch (step.operation) {
                    case 0:
                        target = make_maybe(step.flag, step.value);
                        oracle = step.flag ? MaybeOracle{step.value} : MaybeOracle{};
                        break;
                    case 1:
                        target = sums.at(slot_at(step.source));
                        oracle = lane.oracles.at(step.source);
                        break;
                    case 2: {
                        auto source = run.get_mut(slot_at(step.source).raw()).expect("the slot is below the count");
                        target = std::move(*source);
                        oracle = std::move(lane.oracles.at(step.source));
                        break;
                    }
                    case 3:
                        target = none;
                        oracle = std::nullopt;
                        break;
                    case 4:
                        is_agreed =
                            (target == sums.at(slot_at(step.source))) == (oracle == lane.oracles.at(step.source))
                            && (target != sums.at(slot_at(step.source))) == (oracle != lane.oracles.at(step.source));
                        break;
                    case 5: {
                        Maybe taken = target;
                        is_agreed = std::move(taken).value_or(fallback) == oracle.value_or(fallback) && taken.is_none();
                        break;
                    }
                    case 6: {
                        int turns = 0;
                        for (std::uint64_t const& value : target) {
                            is_agreed = is_agreed && oracle.has_value() && value == *oracle;
                            ++turns;
                        }
                        is_agreed = is_agreed && turns == (oracle.has_value() ? 1 : 0);
                        break;
                    }
                    case 7: {
                        Maybe taken = target;
                        Outcome const converted =
                            std::move(taken)
                                .ok_or(Refusal::gone)
                                .match(
                                    [](std::uint64_t value) noexcept -> Outcome {
                                        return static_cast<std::uint32_t>(value);
                                    },
                                    [](Refusal refusal) noexcept -> Outcome { return err(refusal); });
                        OutcomeOracle const expected_outcome = oracle.has_value()
                                                                 ? OutcomeOracle{static_cast<std::uint32_t>(*oracle)}
                                                                 : OutcomeOracle{std::unexpect, Refusal::gone};
                        is_agreed = state_of(converted) == oracle_state(expected_outcome) && taken.is_none();
                        break;
                    }
                    default:
                        if (oracle.has_value()) {
                            Maybe taken = target;
                            is_agreed =
                                taken.is_some() && std::move(taken).expect("the oracle holds a value") == *oracle;
                        }
                        break;
                }
            });
            if (!is_agreed || !slots.with_view([&lane](auto sums) noexcept { return lane.agrees(sums); })) {
                return false;
            }
        }
        return true;
    });
}

// The property: each step of a sequence leaves each Result in the state of
// its std::expected.
void run_result_sequence(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(test, plan, "the steps of a Result agree with std::expected", RunCount{kRuns}, [](Draw& draw) noexcept {
        Steps const steps = draw_steps(draw, 7);
        auto slots = ::foundation::core::mint_keyed(
            ::foundation::core::fixed_array_owner<Outcome, kSlots>,
            FixedArray<Outcome, kSlots>{Outcome{0u}, Outcome{0u}, Outcome{0u}, Outcome{0u}});
        Lane<OutcomeOracle> lane{};
        for (Step const& step : steps) {
            bool is_agreed = true;
            slots.with_mut([&lane, &is_agreed, step](auto run) noexcept {
                View<Outcome const, kSlots> const sums = run.view();
                auto writer = run.get_mut(slot_at(step.target).raw()).expect("the slot is below the count");
                Outcome& target = *writer;
                OutcomeOracle& oracle = lane.oracles.at(step.target);
                Refusal const refusal = static_cast<Refusal>(step.which);
                std::uint32_t const fallback = 100 + step.value;
                switch (step.operation) {
                    case 0:
                        target = make_outcome(step.flag, step.value, refusal);
                        oracle = step.flag ? OutcomeOracle{step.value} : OutcomeOracle{std::unexpect, refusal};
                        break;
                    case 1:
                        target = sums.at(slot_at(step.source));
                        oracle = lane.oracles.at(step.source);
                        break;
                    case 2: {
                        auto source = run.get_mut(slot_at(step.source).raw()).expect("the slot is below the count");
                        target = std::move(*source);
                        oracle = std::move(lane.oracles.at(step.source));
                        break;
                    }
                    case 3:
                        is_agreed =
                            (target == sums.at(slot_at(step.source))) == (oracle == lane.oracles.at(step.source));
                        break;
                    case 4: {
                        Outcome taken = target;
                        MaybeOracle const value_oracle = oracle.has_value() ? MaybeOracle{*oracle} : MaybeOracle{};
                        Option<std::uint32_t> const value = std::move(taken).ok();
                        is_agreed = value.is_some() == value_oracle.has_value()
                                 && std::move(Option<std::uint32_t>{value}).value_or(fallback)
                                        == value_oracle.value_or(fallback);
                        break;
                    }
                    case 5: {
                        Option<Refusal> const error = target.err();
                        is_agreed = error.is_some() == !oracle.has_value();
                        for (Refusal const& seen : error) {
                            is_agreed = is_agreed && seen == oracle.error();
                        }
                        break;
                    }
                    default: {
                        Outcome taken = target;
                        is_agreed = std::move(taken).value_or(fallback) == oracle.value_or(fallback);
                        break;
                    }
                }
            });
            if (!is_agreed || !slots.with_view([&lane](auto sums) noexcept { return lane.agrees(sums); })) {
                return false;
            }
        }
        return true;
    });
}

// The property: each step of a sequence leaves each OneOf in the state of
// its std::variant.
void run_one_of_sequence(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(test, plan, "the steps of a OneOf agree with std::variant", RunCount{kRuns}, [](Draw& draw) noexcept {
        Steps const steps = draw_steps(draw, 6);
        auto slots = ::foundation::core::mint_keyed(
            ::foundation::core::fixed_array_owner<Reading, kSlots>,
            FixedArray<Reading, kSlots>{Reading{0u}, Reading{0u}, Reading{0u}, Reading{0u}});
        Lane<ReadingOracle> lane{};
        for (Step const& step : steps) {
            bool is_agreed = true;
            slots.with_mut([&lane, &is_agreed, step](auto run) noexcept {
                View<Reading const, kSlots> const sums = run.view();
                auto writer = run.get_mut(slot_at(step.target).raw()).expect("the slot is below the count");
                Reading& target = *writer;
                ReadingOracle& oracle = lane.oracles.at(step.target);
                switch (step.operation) {
                    case 0:
                        target = make_reading(step.which, step.value);
                        if (step.which == 0) {
                            oracle = step.value;
                        } else if (step.which == 1) {
                            oracle = static_cast<Refusal>(step.value % 3u);
                        } else {
                            oracle = static_cast<std::uint16_t>(step.value);
                        }
                        break;
                    case 1:
                        target = sums.at(slot_at(step.source));
                        oracle = lane.oracles.at(step.source);
                        break;
                    case 2: {
                        auto source = run.get_mut(slot_at(step.source).raw()).expect("the slot is below the count");
                        target = std::move(*source);
                        oracle = std::move(lane.oracles.at(step.source));
                        break;
                    }
                    case 3:
                        is_agreed =
                            (target == sums.at(slot_at(step.source))) == (oracle == lane.oracles.at(step.source));
                        break;
                    case 4:
                        is_agreed = target.is<std::uint32_t>() == std::holds_alternative<std::uint32_t>(oracle)
                                 && target.is<Refusal>() == std::holds_alternative<Refusal>(oracle)
                                 && target.is<std::uint16_t>() == std::holds_alternative<std::uint16_t>(oracle);
                        break;
                    default: {
                        std::uint32_t const* const oracle_word = std::get_if<std::uint32_t>(&oracle);
                        std::uint32_t const word =
                            target.get<std::uint32_t>().match([](auto held) noexcept { return *held; },
                                                              [] noexcept { return std::uint32_t{0xFFFFFFFFu}; });
                        is_agreed = word == (oracle_word != nullptr ? *oracle_word : 0xFFFFFFFFu);
                        break;
                    }
                }
            });
            if (!is_agreed || !slots.with_view([&lane](auto sums) noexcept { return lane.agrees(sums); })) {
                return false;
            }
        }
        return true;
    });
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    run_option_sequence(test, plan);
    run_result_sequence(test, plan);
    run_one_of_sequence(test, plan);
    return 0;
}
