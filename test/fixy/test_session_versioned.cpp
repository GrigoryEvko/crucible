// A versioned protocol and the protocol of each of its versions (the section
// on versions of fixy/session/Fold.h).
//
// Each label of a Versioned declares a wire number and the versions that
// have it.  The protocol of version V keeps the branches whose label V has,
// so a peer of an older version and a newer peer run the same protocol, and
// each label keeps its word in each version.

#include <fixy/check/Check.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Projection.h>
#include <fixy/session/Protocol.h>
#include <fixy/session/Transport.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace test_session_versioned_types {

namespace s = ::fixy::session;
namespace tr = ::fixy::session::transition;

struct[[= ::foundation::reflect::stable_number{7}]] Grow {};
struct[[= ::foundation::reflect::stable_number{9}]][[= s::label_until{3}]] Shrink {};
struct[[= ::foundation::reflect::stable_number{11}]][[= s::label_since{2}]] Pause {};
struct[[= ::foundation::reflect::stable_number{13}]][[= s::label_since{5}]] Later {};
struct[[= ::foundation::reflect::stable_number{15}]][[= s::label_since{3}]][[= s::label_until{3}]] Never {};
struct[[= ::foundation::reflect::stable_number{17}]][[= s::label_since{1}]][[= s::label_since{2}]] Twice {};
struct Plain {};
struct Other {};

template <class Label>
using Pick = s::Send<s::Labelled<Label, void>, s::End>;

using Menu = s::Select<Pick<Grow>, Pick<Shrink>, Pick<Pause>>;
using Resize = s::Versioned<s::Versions{.oldest = 1, .current = 3}, Menu>;

// The protocol of each version keeps the labels that the version has.
static_assert(s::is_well_formed_v<Resize>);
static_assert(std::is_same_v<s::at_version_t<Resize, 1>, s::Select<Pick<Grow>, Pick<Shrink>>>);
static_assert(std::is_same_v<s::at_version_t<Resize, 2>, Menu>);
static_assert(std::is_same_v<s::at_version_t<Resize, 3>, s::Select<Pick<Grow>, Pick<Pause>>>);
static_assert(s::speaks_version_v<Resize, 1> && s::speaks_version_v<Resize, 3>);
static_assert(!s::speaks_version_v<Resize, 0> && !s::speaks_version_v<Resize, 4>,
              "a version outside the versions of the protocol has no protocol");
static_assert(!s::speaks_version_v<Menu, 1>, "a protocol with no Versioned speaks no version");
static_assert(s::at_version_t<Resize, 1>::branch_count == 2 && s::at_version_t<Resize, 3>::branch_count == 2,
              "the handle of a version has no branch for a label that the version drops");

// A label keeps its word in each version, at each place.
static_assert(s::branch_wire_word_v<s::at_version_t<Resize, 2>, 2>
              == s::branch_wire_word_v<s::at_version_t<Resize, 3>, 1>);
static_assert(s::branch_wire_word_v<s::at_version_t<Resize, 1>, 0>
              == s::branch_wire_word_v<s::at_version_t<Resize, 3>, 0>);

// The dual of each version is the version of the dual.
using Answer =
    s::Versioned<s::Versions{.oldest = 1, .current = 3},
                 s::Offer<s::Recv<s::Labelled<Grow, void>, s::End>, s::Recv<s::Labelled<Shrink, void>, s::End>,
                          s::Recv<s::Labelled<Pause, void>, s::End>>>;
static_assert(std::is_same_v<s::dual_of_t<Resize>, Answer>);
static_assert(std::is_same_v<s::dual_of_t<s::at_version_t<Resize, 3>>, s::at_version_t<Answer, 3>>);

// A loop, a sequence and a Retired keep their form in each version.
using Turns = s::Versioned<s::Versions{.oldest = 1, .current = 3},
                           s::Loop<s::Retired<4, s::Select<s::Send<s::Labelled<Grow, void>, s::Continue>,
                                                           s::Send<s::Labelled<Shrink, void>, s::End>,
                                                           s::Send<s::Labelled<Pause, void>, s::End>>>>>;
static_assert(s::is_well_formed_v<Turns>);
static_assert(std::is_same_v<s::at_version_t<Turns, 3>,
                             s::Loop<s::Retired<4, s::Select<s::Send<s::Labelled<Grow, void>, s::Continue>,
                                                             s::Send<s::Labelled<Pause, void>, s::End>>>>>);
using Steps = s::Versioned<s::Versions{.oldest = 2, .current = 3}, s::Send<s::Labelled<Pause, int>, Menu>>;
static_assert(s::is_well_formed_v<Steps>, "the keyed step is in each version from 2 to 3");

// The rules of the section on versions.
constexpr std::meta::info reg = ^^s::combinators;
static_assert(tr::first_version_fault(reg, ^^Resize).fault == tr::version_fault::none);
static_assert(tr::first_version_fault(reg, ^^s::Send<int, Resize>).fault == tr::version_fault::versioned_not_at_root);
static_assert(tr::first_version_fault(reg, ^^s::Versioned<s::Versions{.oldest = 3, .current = 1}, Menu>).fault
              == tr::version_fault::versions_out_of_order);
static_assert(tr::first_version_fault(reg,
                                      ^^s::Versioned<s::Versions{.oldest = 1, .current = 1}, s::Select<s::End, s::End>>)
                  .fault
              == tr::version_fault::positional_choice);
static_assert(tr::first_version_fault(
                  reg, ^^s::Versioned<s::Versions{.oldest = 1, .current = 1}, s::Select<Pick<Plain>, Pick<Other>>>)
                  .fault
              == tr::version_fault::label_without_number);
static_assert(tr::first_version_fault(
                  reg, ^^s::Versioned<s::Versions{.oldest = 1, .current = 3}, s::Select<Pick<Grow>, Pick<Never>>>)
                  .fault
              == tr::version_fault::label_span_not_valid);
static_assert(tr::first_version_fault(
                  reg, ^^s::Versioned<s::Versions{.oldest = 1, .current = 3}, s::Select<Pick<Grow>, Pick<Twice>>>)
                  .fault
              == tr::version_fault::label_span_not_valid);
static_assert(tr::first_version_fault(
                  reg, ^^s::Versioned<s::Versions{.oldest = 1, .current = 3}, s::Select<Pick<Grow>, Pick<Later>>>)
                  .fault
              == tr::version_fault::label_since_after_current);
static_assert(tr::first_version_fault(
                  reg, ^^s::Versioned<s::Versions{.oldest = 1, .current = 3}, s::Select<Pick<Shrink>, Pick<Pause>>>)
                      .fault
                  == tr::version_fault::none,
              "version 1 keeps Shrink, version 2 keeps both, and version 3 keeps Pause");
static_assert(
    tr::first_version_fault(reg, ^^s::Versioned<s::Versions{.oldest = 1, .current = 3}, s::Select<Pick<Shrink>>>).fault
    == tr::version_fault::choice_empty_in_a_version);
static_assert(tr::first_version_fault(
                  reg, ^^s::Versioned<s::Versions{.oldest = 1, .current = 3}, s::Send<s::Labelled<Pause, int>, s::End>>)
                  .fault
              == tr::version_fault::keyed_step_not_in_every_version);
static_assert(!s::is_well_formed_v<s::Send<int, Resize>>);
static_assert(!s::is_well_formed_v<s::Versioned<s::Versions{.oldest = 1, .current = 1}, s::Select<s::End, s::End>>>);

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The Resource of the run: the word that the handle wrote.
struct WordWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    std::uint64_t written = 0;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};

// A handle of a versioned protocol steps its current version, so branch 1
// of version 3 is Pause, and the handle sends the number of Pause.
void run_current_version() {
    auto head = s::mint_session<Resize>(kTest, WordWire{});
    WordWire const wire = std::move(head)
                              .template select<1>([](WordWire& own, s::LabelWord word) noexcept {
                                  own.written = std::to_underlying(word);
                                  return true;
                              })
                              .close();
    CRUCIBLE_TEST_ASSERT(kTest, wire.written == (std::uint64_t{11} | tr::label_word_bit));
}

}  // namespace

}  // namespace test_session_versioned_types

int main() {
    test_session_versioned_types::run_current_version();
    ::fixy::check::pass(::fixy::TestRunnerCtx{::foundation::effects::testing::test()}, "test_session_versioned: OK\n");
    return 0;
}
