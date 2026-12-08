// The holder of laps of foundation/core/LapSealed.h: the first objects of a
// new holder, a lap that builds its object in the storage of its slot and
// ends the object of the last lap, the arguments of the door, the copy of a
// run of slots, and a run that passes the last slot.

#include <foundation/core/LapSealed.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Array.h>
#include <foundation/core/Index.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

namespace core = ::foundation::core;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The count of the ends of each Counted object.
std::uint32_t g_ends = 0;

// An object whose end counts itself.
struct Counted final {
    std::uint32_t value = 0;
    std::uint32_t pad_word = 0;

    constexpr Counted() noexcept = default;
    constexpr explicit Counted(std::uint32_t from) noexcept : value{from} {}
    Counted(Counted&& other) noexcept : value{other.value} {}
    Counted& operator=(Counted&&) = delete("the test only builds a Counted in place");
    ~Counted() { ++g_ends; }
};

template <std::size_t N>
[[nodiscard]] core::Index<N> slot_at(std::size_t position) noexcept {
    return core::Index<N>::check(position).expect("the position is below the count of the slots");
}

// The sum of the objects of each slot of a holder, through copy_run.
template <std::size_t N>
[[nodiscard]] std::uint32_t sum_of(core::LapSealed<std::uint32_t, N> const& laps) noexcept {
    auto copied = core::mint_keyed(core::fixed_array_owner<std::uint32_t, N>);
    copied.with_mut([&laps](auto run) noexcept {
        laps.copy_run(0, std::move(run)).expect("the run of each slot fits the holder");
    });
    std::uint32_t sum = 0;
    copied.with_view([&sum](auto view) noexcept {
        for (std::uint32_t const value : view) {
            sum += value;
        }
    });
    return sum;
}

void test_a_new_holder_holds_value_initialized_objects() {
    core::LapSealed<std::uint32_t, 8> const laps{};
    CRUCIBLE_TEST_ASSERT(kTest, sum_of(laps) == 0);
}

void test_a_lap_builds_its_object_in_its_slot() {
    core::LapSealed<std::uint32_t, 4> laps{};
    std::uint32_t const seen = laps.with_next_lap(
        slot_at<4>(2), []() noexcept { return std::uint32_t{40}; },
        [](core::LapRef<std::uint32_t> lap) noexcept { return **lap + 2; });
    CRUCIBLE_TEST_ASSERT(kTest, seen == 42 && sum_of(laps) == 40);

    // A second lap of the same slot replaces the object, and the other slots
    // keep their objects.
    laps.with_next_lap(
        slot_at<4>(2), []() noexcept { return std::uint32_t{5}; }, [](core::LapRef<std::uint32_t>) noexcept {});
    laps.with_next_lap(
        slot_at<4>(0), []() noexcept { return std::uint32_t{1}; }, [](core::LapRef<std::uint32_t>) noexcept {});
    CRUCIBLE_TEST_ASSERT(kTest, sum_of(laps) == 6);
}

void test_a_lap_ends_the_object_of_the_last_lap() {
    g_ends = 0;
    {
        core::LapSealed<Counted, 4> laps{};
        CRUCIBLE_TEST_ASSERT(kTest, g_ends == 0);
        std::uint32_t const seen = laps.with_next_lap(
            slot_at<4>(1), []() noexcept { return Counted{11}; },
            [](core::LapRef<Counted> lap) noexcept { return (*lap)->value; });
        // The build gives a prvalue, so the lap ends one object, the first
        // object of the slot, and moves none.
        CRUCIBLE_TEST_ASSERT(kTest, seen == 11 && g_ends == 1);
    }
    // The end of the holder ends the object of each of the four slots.
    CRUCIBLE_TEST_ASSERT(kTest, g_ends == 5);
}

void test_the_door_gives_the_body_its_arguments() {
    core::LapSealed<std::uint32_t, 2> laps{};
    std::uint32_t total = 3;
    std::uint32_t const scale = 10;
    laps.with_next_lap(
        slot_at<2>(1), []() noexcept { return std::uint32_t{4}; },
        [](core::LapRef<std::uint32_t> lap, std::uint32_t& sum, std::uint32_t const& factor) noexcept {
            sum += **lap * factor;
        },
        total, scale);
    CRUCIBLE_TEST_ASSERT(kTest, total == 43);
}

void test_a_run_past_the_last_slot_writes_nothing() {
    core::LapSealed<std::uint32_t, 4> laps{};
    laps.with_next_lap(
        slot_at<4>(3), []() noexcept { return std::uint32_t{9}; }, [](core::LapRef<std::uint32_t>) noexcept {});
    auto copied = core::mint_keyed(core::fixed_array_owner<std::uint32_t, 2>);
    bool const is_refused =
        copied.with_mut([&laps](auto run) noexcept { return laps.copy_run(3, std::move(run)).is_err(); });
    bool const is_copied =
        copied.with_mut([&laps](auto run) noexcept { return laps.copy_run(2, std::move(run)).is_ok(); });
    std::uint32_t last = 0;
    copied.with_view([&last](auto view) noexcept { last = view.at(slot_at<2>(1)); });
    CRUCIBLE_TEST_ASSERT(kTest, is_refused && is_copied && last == 9);
}

}  // namespace

int main() {
    test_a_new_holder_holds_value_initialized_objects();
    test_a_lap_builds_its_object_in_its_slot();
    test_a_lap_ends_the_object_of_the_last_lap();
    test_the_door_gives_the_body_its_arguments();
    test_a_run_past_the_last_slot_writes_nothing();
    ::fixy::check::pass(kTest, "test_core_lap_sealed: PASSED\n");
    return 0;
}
