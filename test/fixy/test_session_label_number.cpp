// The declared wire number of a label, and the retired numbers of a choice
// (rules 8 and 9 of the section on branches and labels of
// fixy/session/Fold.h).
//
// A label that declares a number puts the number on the wire with the top
// bit set, so a rename of the label, a move to another namespace and a new
// place of its branch keep its word.  A choice whose labels each declare a
// number can retire the numbers of labels that it no longer has.

#include <fixy/check/Check.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Projection.h>
#include <fixy/session/Protocol.h>
#include <fixy/session/Transport.h>

#include <type_traits>
#include <utility>

namespace test_session_label_number_types {

namespace s = ::fixy::session;
namespace tr = ::fixy::session::transition;

struct[[= ::foundation::reflect::stable_number{7}]] Grow {};
struct[[= ::foundation::reflect::stable_number{9}]] Shrink {};
struct[[= ::foundation::reflect::stable_number{7}]] Expand {};
struct[[= ::foundation::reflect::stable_number{11}]] Pause {};
struct Plain {};
struct Other {};
struct[[= ::foundation::reflect::stable_number{std::uint64_t{1} << 63}]] Huge {};
struct[[= ::foundation::reflect::stable_number{3}]][[= ::foundation::reflect::stable_number{4}]] Twice {};

// The same label under a different name, in a different namespace.
namespace moved {
struct[[= ::foundation::reflect::stable_number{7}]] Grown {};
}  // namespace moved

template <class Label>
using Pick = s::Send<s::Labelled<Label, void>, s::End>;

using Menu = s::Select<Pick<Grow>, Pick<Shrink>>;
using MenuSwapped = s::Select<Pick<Shrink>, Pick<Grow>>;
using MenuMoved = s::Select<Pick<moved::Grown>, Pick<Shrink>>;

// The word of a numbered label is its number with the top bit set.
static_assert(tr::label_word_of(^^s::Labelled<Grow, void>) == (std::uint64_t{7} | tr::label_word_bit));
static_assert(tr::declared_label_number_of(^^s::Labelled<Plain, void>).count == 0);
static_assert(tr::label_word_of(^^s::Labelled<Plain, void>)
                  == (::foundation::reflect::stable_type_id(^^s::Labelled<Plain, void>) | tr::label_word_bit),
              "a label with no number keeps the stable id of its key");

// A rename and a reorder keep the word.
static_assert(s::branch_wire_word_v<Menu, 0> == s::branch_wire_word_v<MenuMoved, 0>,
              "a label under a new name and namespace keeps its number");
static_assert(s::branch_wire_word_v<Menu, 0> == s::branch_wire_word_v<MenuSwapped, 1>,
              "a label keeps its number in another place");
static_assert(s::branch_of_wire_word<MenuSwapped>(s::branch_wire_word_v<Menu, 1>) == 0,
              "the reader finds a numbered label by its number");
static_assert(s::step_wire_word_v<s::Send<s::PeerMsg<Plain, Shrink, int>, s::End>> == s::branch_wire_word_v<Menu, 1>,
              "a keyed message reads the number of its label");

// Rule 8: each label of a keyed choice declares a number or none does, no
// two labels declare one number, and a number is valid.
static_assert(s::is_well_formed_v<Menu>);
static_assert(tr::first_faulty_choice(^^s::combinators, ^^s::Select<Pick<Grow>, Pick<Plain>>).fault
              == tr::choice_fault::mixed_label_numbers);
static_assert(tr::first_faulty_choice(^^s::combinators, ^^s::Select<Pick<Grow>, Pick<Expand>>).fault
              == tr::choice_fault::repeated_label_number);
static_assert(tr::first_faulty_choice(^^s::combinators, ^^s::Select<Pick<Huge>, Pick<Shrink>>).fault
              == tr::choice_fault::label_number_not_valid);
static_assert(tr::first_faulty_choice(^^s::combinators, ^^s::Select<Pick<Twice>, Pick<Shrink>>).fault
              == tr::choice_fault::label_number_not_valid);
static_assert(!s::is_well_formed_v<s::Select<Pick<Grow>, Pick<Plain>>>);
static_assert(!s::is_well_formed_v<s::Select<Pick<Grow>, Pick<Expand>>>);

// Rule 9: a Retired retires a number that no label of the choice below
// declares.
using Trimmed = s::Retired<4, s::Retired<5, Menu>>;
static_assert(s::is_well_formed_v<Trimmed>);
static_assert(s::is_well_formed_v<s::Retired<4, Pick<Grow>>>, "a keyed step is a choice of one branch");
static_assert(tr::first_faulty_choice(^^s::combinators, ^^s::Retired<7, Menu>).fault
              == tr::choice_fault::retired_label_number);
static_assert(tr::first_faulty_choice(^^s::combinators, ^^s::Retired<4, s::Retired<4, Menu>>).fault
              == tr::choice_fault::retired_number_repeated);
static_assert(tr::first_faulty_choice(^^s::combinators, ^^s::Retired<4, s::Send<int, s::End>>).fault
              == tr::choice_fault::retired_without_numbered_labels);
static_assert(tr::first_faulty_choice(^^s::combinators, ^^s::Retired<4, s::Select<Pick<Plain>, Pick<Other>>>).fault
              == tr::choice_fault::retired_without_numbered_labels);
static_assert(!s::is_well_formed_v<s::Retired<9, Menu>>);
static_assert(!s::is_well_formed_v<s::Retired<std::uint64_t{1} << 63, Menu>>, "a retired number is a valid number");

// The dual keeps each retired number, and the dual of the dual is the
// protocol.
using TrimmedDual = s::Retired<
    4, s::Retired<5, s::Offer<s::Recv<s::Labelled<Grow, void>, s::End>, s::Recv<s::Labelled<Shrink, void>, s::End>>>>;
static_assert(std::is_same_v<s::dual_of_t<Trimmed>, TrimmedDual>);
static_assert(std::is_same_v<s::dual_of_t<TrimmedDual>, Trimmed>);

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The Resource of the run: the word that the handle wrote.
struct WordWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    std::uint64_t written = 0;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};

// The handle steps through the Retired wrappers, and the select of a branch
// sends the declared number of its label.
void run_select_through_retired() {
    auto head = s::mint_session<Trimmed>(kTest, WordWire{});
    WordWire const wire = std::move(head)
                              .template select<1>([](WordWire& own, s::LabelWord word) noexcept {
                                  own.written = std::to_underlying(word);
                                  return true;
                              })
                              .close();
    CRUCIBLE_TEST_ASSERT(kTest, wire.written == (std::uint64_t{9} | tr::label_word_bit));
}

}  // namespace

}  // namespace test_session_label_number_types

int main() {
    test_session_label_number_types::run_select_through_retired();
    ::fixy::check::pass(::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                        "test_session_label_number: OK\n");
    return 0;
}
