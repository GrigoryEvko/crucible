// The deaths of the lend count (foundation/core/LendCount.h) of a SmallList and
// of a GrowText.  A frame door lends the storage of a SmallList or of a
// GrowText to its body.  Each change below comes from a
// function that the body calls.  Each such change ends the process in each
// build: an append, also when the storage has room, a clear, a move, a freeze
// and the end of the owner.  The move of the owner into the frame of with_mut
// (foundation/core/Frame.h) is such a move.  More than 255 lends of one owner
// end the process too, and append_self refuses a window outside its text.
//
// The arm gate of a frame door (call_arm of foundation/core/DoorGates.h)
// refuses a body that captures a writer of the owner, so a body of the test
// reaches its owner through a static, in a PROBE region.  The stop at run time
// is the subject of the test.
//
// Each death runs in a child process through expect_dies of the Check
// family, which requires SIGABRT and the text of the refusal.  Each child
// makes its own static owner.  The controls
// then show that the same changes run after the frame, and that 255 nested
// lends of a const owner run.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Grow.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/SmallList.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <utility>

namespace {

namespace core = ::foundation::core;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;

constexpr ::fixy::TextView kLentChange{
    "an append, a clear, a move, a freeze or the end of a growable owner while a frame door lends its storage"};
constexpr ::fixy::TextView kLendOverflow{
    "more frame doors lend what one owner holds at one time than the word of its LendCount can count"};

[[nodiscard]] ::foundation::effects::Alloc allocation() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

using IntList = core::SmallList<int, 2>;

// A list of three integers.  Its heap storage holds one cache line of
// integers, so an append of a fourth one does not grow the storage.
[[nodiscard]] IntList small_list() noexcept {
    IntList list = core::mint_small_list<int, 2>(core::Quantity<core::unit::Element, std::size_t>{64});
    for (int value = 1; value <= 3; ++value) {
        list.append(allocation(), value).expect("the list is below its maximum");
    }
    return list;
}

[[nodiscard]] core::GrowText small_text() noexcept {
    core::GrowText text = core::mint_grow_text(64);
    text.append(allocation(), "abc").expect("the text is below its maximum");
    return text;
}

// The changes that a body calls.  Each one is opaque to the optimizer, so
// the death comes from the count and not from a fold of the frame.
[[gnu::noipa]] void append_to(IntList& list) noexcept {
    list.append(allocation(), 4).expect("the list is below its maximum");
}

[[gnu::noipa]] void clear(IntList& list) noexcept { list.clear(); }

[[gnu::noipa]] std::size_t move_out(IntList& list) noexcept {
    IntList const taken = std::move(list);
    return taken.size();
}

[[gnu::noipa]] void append_to(core::GrowText& text) noexcept {
    text.append(allocation(), 'd').expect("the text is below its maximum");
}

[[gnu::noipa]] std::size_t freeze_text(core::GrowText& text) noexcept {
    core::HeapText const frozen = core::freeze(std::move(text));
    return frozen.size();
}

// A FixedList counts no lend of its elements, so its clear ends the lent list
// with no earlier check, and the list itself sees its end.
[[gnu::noipa]] void drop(core::FixedList<IntList, 1>& held) noexcept { held.clear(); }

// The frame door of an owner moves the list into its frame and gives it back.
[[gnu::noipa]] std::size_t frame_of(IntList& list) noexcept {
    auto [count, back] = core::with_mut(std::move(list), [](auto out) noexcept { return out.size(); });
    list = std::move(back);
    return count;
}

// Nests depth lends of one const owner, one in the body of the next.
template <class Owner>
[[gnu::noipa]] std::size_t lend_nested(Owner const& owner, int depth) noexcept {
    return owner.with_view(
        [&owner, depth](auto view) noexcept { return depth == 1 ? view.size() : lend_nested(owner, depth - 1); });
}

// The static owners of the deaths.  The parent process makes none of them.
[[nodiscard]] IntList& static_list() noexcept {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[static-list](loan-key-static): an oracle of the order of an owner: its element reaches it through a static")
    static IntList list = small_list();
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    return list;
}

[[nodiscard]] core::GrowText& static_text() noexcept {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[static-text](loan-key-static): an oracle of the order of an owner: its element reaches it through a static")
    static core::GrowText text = small_text();
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    return text;
}

[[nodiscard]] core::FixedList<IntList, 1>& static_held() noexcept {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[held](loan-key-static): an oracle of the order of an owner: its element reaches it through a static")
    static core::FixedList<IntList, 1> held{};
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    return held;
}

void append_from_callee() noexcept {
    static_cast<void>(static_list().with_view([](core::View<int const> view) noexcept {
        append_to(static_list());
        return view.size();
    }));
}

void clear_from_callee() noexcept {
    static_cast<void>(static_list().with_view([](core::View<int const> view) noexcept {
        clear(static_list());
        return view.size();
    }));
}

void move_from_callee() noexcept {
    static_cast<void>(static_list().with_view(
        [](core::View<int const> view) noexcept { return move_out(static_list()) + view.size(); }));
}

void text_append_from_callee() noexcept {
    static_cast<void>(static_text().with_view([](::fixy::TextView characters) noexcept {
        append_to(static_text());
        return characters.size();
    }));
}

void freeze_from_callee() noexcept {
    static_cast<void>(static_text().with_view(
        [](::fixy::TextView characters) noexcept { return freeze_text(static_text()) + characters.size(); }));
}

void end_from_callee() noexcept {
    static_cast<void>(static_held().append(small_list()));
    for (IntList const& list : std::as_const(static_held()).view()) {
        static_cast<void>(list.with_view([](core::View<int const> view) noexcept {
            drop(static_held());
            return view.size();
        }));
    }
}

// A callee of a frame door takes the lent list into the frame of with_mut.
// The move would give the lent storage to a second frame.
void unique_frame_from_callee() noexcept {
    static_cast<void>(static_list().with_view(
        [](core::View<int const> view) noexcept { return frame_of(static_list()) + view.size(); }));
}

// The 256th nested lend of one owner, past the count of one byte.
void overflow_the_list_count() noexcept {
    IntList const list = small_list();
    static_cast<void>(lend_nested(list, 256));
}

void overflow_the_text_count() noexcept {
    core::GrowText const text = small_text();
    static_cast<void>(lend_nested(text, 256));
}

void append_self_outside() noexcept {
    core::GrowText text = small_text();
    static_cast<void>(text.append_self(allocation(), 2, 4));
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    expect_dies(test, append_from_callee, kLentChange);
    expect_dies(test, clear_from_callee, kLentChange);
    expect_dies(test, move_from_callee, kLentChange);
    expect_dies(test, text_append_from_callee, kLentChange);
    expect_dies(test, freeze_from_callee, kLentChange);
    expect_dies(test, end_from_callee, kLentChange);
    expect_dies(test, unique_frame_from_callee, kLentChange);
    expect_dies(test, overflow_the_list_count, kLendOverflow);
    expect_dies(test, overflow_the_text_count, kLendOverflow);
    expect_dies(test, append_self_outside,
                ::fixy::TextView{"append_self got the 4 characters from 2 of a text of 3 characters"});

    // The controls: the same changes after the frame, and 255 nested lends.
    IntList list = small_list();
    std::size_t const before = list.with_view([](core::View<int const> view) noexcept { return view.size(); });
    append_to(list);
    CRUCIBLE_TEST_ASSERT(test, frame_of(list) == 4 && list.size() == 4);
    clear(list);
    CRUCIBLE_TEST_ASSERT(test, before == 3 && list.size() == 0);
    IntList const nested = small_list();
    CRUCIBLE_TEST_ASSERT(test, lend_nested(nested, 255) == 3);
    core::GrowText const nested_text = small_text();
    CRUCIBLE_TEST_ASSERT(test, lend_nested(nested_text, 255) == 3);
    core::GrowText text = small_text();
    std::size_t const characters = text.with_view([](::fixy::TextView view) noexcept { return view.size(); });
    append_to(text);
    CRUCIBLE_TEST_ASSERT(test, characters == 3 && freeze_text(text) == 4);

    pass(test, "test_core_grow_lend: PASSED\n");
    return 0;
}
