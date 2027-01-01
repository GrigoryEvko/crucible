// The proof of the GIL (vessel/torch/gil_proof.h), its mint (gil_held.h) and the
// cells that it opens (gil_cell.h), in a process with no Python interpreter.
//
//   - GilHeld does not copy, its assignments are deleted, no byte makes one, and
//     no code outside its two doors constructs it.  It moves, because an Option
//     of it moves it out of the mint.  Its marks keep it from another thread: it
//     is not Sendable and not Shareable.
//   - A GilCell gives the result of a body, keeps what a body wrote, and takes
//     no body that can throw or that gives a reference.  A frame after a frame
//     opens it again.  A frame inside of a frame of the same cell ends the
//     process, and one inside of a frame of another cell does not.
//   - GilSlots gives the value before the one that it takes, and each slot keeps
//     its own.
//   - gil_entry gives a function of the type that CPython calls, and each call
//     of it reaches the body with the arguments of the call.
//   - This process links no libpython, so the weak symbol PyGILState_Check is
//     null.  mint_gil_held then gives none and calls nothing, which is the
//     arm that refuses each read of a PyTorch object when the symbol does not
//     resolve.  test_gil_entries.py of the vessel tests the other arms in the
//     Python process.

#include "../vessel/torch/gil_cell.h"
#include "../vessel/torch/gil_held.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/Transfer.h>
#include <foundation/effects/Effect.h>

#include <type_traits>

namespace {

using crucible::vessel::gil_entry;
using crucible::vessel::GilCell;
using crucible::vessel::GilCellBody;
using crucible::vessel::GilHeld;
using crucible::vessel::GilSlots;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

static_assert(!std::is_default_constructible_v<GilHeld>, "only the two doors construct the proof");
static_assert(!std::is_copy_constructible_v<GilHeld>);
static_assert(!std::is_copy_assignable_v<GilHeld>);
static_assert(!std::is_move_assignable_v<GilHeld>);
static_assert(std::is_nothrow_move_constructible_v<GilHeld>, "an Option of the proof moves it out of the mint");
static_assert(!::foundation::transfer::Sendable<GilHeld>, "the proof stays on the thread that holds the GIL");
static_assert(!::foundation::transfer::Shareable<GilHeld>, "no second thread reads the proof through a reference");
static_assert(!std::is_trivially_copyable_v<GilHeld>, "no bytes make the proof");
static_assert(std::is_empty_v<GilHeld>, "the proof costs no byte");
static_assert(std::is_same_v<decltype(crucible::vessel::mint_gil_held()), ::fixy::Option<GilHeld>>);

// Some state that two words of a module make.
struct Tally {
    uint32_t count = 0;
    uint32_t last = 0;
};

struct GivesWord {
    [[nodiscard]] uint32_t operator()(Tally& tally) const noexcept { return tally.count; }
};
struct GivesReference {
    [[nodiscard]] uint32_t& operator()(Tally& tally) const noexcept { return tally.count; }
};
struct CanThrow {
    [[nodiscard]] uint32_t operator()(Tally& tally) const { return tally.count; }
};
static_assert(GilCellBody<GivesWord, Tally>);
static_assert(!GilCellBody<GivesReference, Tally>, "no reference to the value leaves a frame");
static_assert(!GilCellBody<CanThrow, Tally>, "an error would leave the value open");
static_assert(!std::is_copy_constructible_v<GilCell<Tally>> && !std::is_move_constructible_v<GilCell<Tally>>);

// The cells of this process, as a module holds its own.
inline constinit GilCell<Tally> tally_cell{};
inline constinit GilCell<Tally> other_cell{};

uint32_t add_word(GilHeld const& gil, uint32_t first, uint32_t second) {
    tally_cell.with(gil, [first, second](Tally& tally) noexcept {
        ++tally.count;
        tally.last = first * 10 + second;
    });
    return tally_cell.with(gil, GivesWord{});
}

uint32_t read_last(GilHeld const& gil) {
    return tally_cell.with(gil, [](Tally const& tally) noexcept { return tally.last; });
}

// The type of an entry is the one of the body with no proof in it.
static_assert(std::is_same_v<std::remove_const_t<decltype(gil_entry<&add_word>)>, uint32_t (*)(uint32_t, uint32_t)>);

void test_entries_open_the_cell(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, gil_entry<&add_word>(4, 2) == 1);
    CRUCIBLE_TEST_ASSERT(test, gil_entry<&read_last>() == 42);
    CRUCIBLE_TEST_ASSERT(test, gil_entry<&add_word>(1, 7) == 2);
    CRUCIBLE_TEST_ASSERT(test, gil_entry<&read_last>() == 17);
    pass(test, "  test_entries_open_the_cell: PASSED\n");
}

// A body that opens another cell than its own.
uint32_t copy_count(GilHeld const& gil) {
    return tally_cell.with(gil, [&gil](Tally& tally) noexcept {
        other_cell.with(gil, [count = tally.count](Tally& other) noexcept { other.count = count; });
        return tally.count;
    });
}

// A body that opens its own cell again, through a function that it calls.
uint32_t read_inside(GilHeld const& gil) {
    return tally_cell.with(gil, [&gil](Tally& tally) noexcept { return tally.count + read_last(gil); });
}

// The slots of this process, as the dispatch library holds its plans.
inline constinit GilSlots<uint32_t, 3> slots{};

// Puts a word into a slot, and gives the one before it, or 0 for an empty slot.
uint32_t exchange_word(GilHeld const& gil, uint32_t place, uint32_t word) {
    return slots.exchange(gil, ::fixy::Index<3>::check(place).expect("a place of the slots"), ::fixy::some(word))
        .value_or(uint32_t{0});
}

void test_slots_exchange_values(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, gil_entry<&exchange_word>(1, 5) == 0);
    CRUCIBLE_TEST_ASSERT(test, gil_entry<&exchange_word>(1, 6) == 5);
    CRUCIBLE_TEST_ASSERT(test, gil_entry<&exchange_word>(2, 7) == 0);
    CRUCIBLE_TEST_ASSERT(test, gil_entry<&exchange_word>(1, 8) == 6);
    pass(test, "  test_slots_exchange_values: PASSED\n");
}

[[gnu::noipa]] void open_twice() noexcept { static_cast<void>(gil_entry<&read_inside>()); }

void test_one_frame_at_a_time(TestRunnerCtx const& test) {
    const uint32_t count = gil_entry<&copy_count>();
    CRUCIBLE_TEST_ASSERT(test, count == gil_entry<&copy_count>());
    ::fixy::check::expect_dies(
        test, [] noexcept { open_twice(); },
        ::fixy::TextView{"GilCell: a body opened the value of its own cell again"});
    pass(test, "  test_one_frame_at_a_time: PASSED\n");
}

void test_no_interpreter(TestRunnerCtx const& test) {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[reads-address-weak]: the test reads the address of the weak symbol of the interpreter")
    const bool is_symbol_null = PyGILState_Check == nullptr;
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    CRUCIBLE_FATAL_INVARIANT(is_symbol_null);
    CRUCIBLE_FATAL_INVARIANT(crucible::vessel::mint_gil_held().is_none());
    pass(test, "  test_no_interpreter: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_no_interpreter(test);
    test_entries_open_the_cell(test);
    test_slots_exchange_values(test);
    test_one_frame_at_a_time(test);
    return 0;
}
