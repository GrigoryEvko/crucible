// The steps over a pole of a channel whose table moves the label words of
// the channel.  The test plants a pole table, in a probe region that the
// plugin rules admit, for a log of words: its write takes a value, its
// write_word takes a LabelWord and the position after it, and its read_word
// gives a LabelWord.  A Select with a label, a
// keyed send, a keyed receive and a branch then take the context of the
// step, and the table moves each word, so no caller writes a transport.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Projection.h>

#include <foundation/Quarantine.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace pole_words_test {
namespace s = ::fixy::session;

// The label key of the keyed message.  A key has a stable identity, so it
// stands in a named namespace.
struct Hello {};

struct TokenTag {
    using permission_row = ::foundation::effects::Row<>;
};

// A log of words.  Each value and each word takes one slot, in the order of
// the writes.  The token end only shows the gate of a token send.
struct WordLog {
    struct ProducerEnd {
        static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
        using channel_type = WordLog;
        [[no_unique_address]] s::MoveOnlyResource move_only{};
    };
    struct ConsumerEnd {
        static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
        using channel_type = WordLog;
        [[no_unique_address]] s::MoveOnlyResource move_only{};
    };
    struct TokenEnd {
        using channel_type = WordLog;
        [[no_unique_address]] s::MoveOnlyResource move_only{};
    };
};

// The slots of the one log of the test.
inline ::fixy::FixedList<std::uint64_t, 8> g_slots{};
// For each word that the producer wrote, whether a send of a value follows.
inline ::fixy::FixedList<bool, 8> g_values_follow{};

// The position is a send of a number.
template <class Position>
inline constexpr bool stands_at_a_value_v = false;
template <class After>
inline constexpr bool stands_at_a_value_v<s::Send<int, After>> = true;

[[nodiscard]] inline ::fixy::Option<std::uint64_t> take_slot() noexcept { return g_slots.remove(::fixy::index<0>()); }

// The producer picks the branch with a word, sends a value, then sends the
// keyed message: its label word and then its value.
using Producer = s::Select<s::Send<int, s::Send<s::Labelled<Hello, int>, s::End>>, s::End>;
using Consumer = s::dual_of_t<Producer>;

template <class Pole>
inline constexpr bool is_word_log_pole_v =
    std::same_as<Pole, WordLog::ProducerEnd> || std::same_as<Pole, WordLog::ConsumerEnd>
    || std::same_as<Pole, WordLog::TokenEnd>;

}  // namespace pole_words_test

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[pole-table-moves](declaration): the test plants a pole table that moves the label words of its channel")
namespace fixy::session::pole_tables::pole_words_probe {
template <class Pole>
    requires pole_words_test::is_word_log_pole_v<Pole>
struct word_log_protocols {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    using self_protocol = std::conditional_t<std::same_as<Pole, pole_words_test::WordLog::ConsumerEnd>,
                                             pole_words_test::Consumer, pole_words_test::Producer>;
    using peer_protocol = ::fixy::session::dual_of_t<self_protocol>;

    template <::foundation::effects::IsCtx Ctx>
    [[nodiscard]] static constexpr bool write(Ctx const& /*ctx*/, Pole& /*pole*/, int& value) noexcept {
        // The test sends no negative value, so a value that does not fit has
        // no room in the log.
        return ::fixy::narrow<std::uint64_t>(value).match(
            [](std::uint64_t slot) noexcept { return pole_words_test::g_slots.append(slot).is_ok(); },
            []() noexcept { return false; });
    }
    // The log takes a slot for each word, and it notes whether the sender
    // stands at a send of a value after the word.
    template <class Next, ::foundation::effects::IsCtx Ctx>
    [[nodiscard]] static constexpr bool write_word(Ctx const& /*ctx*/, Pole& /*pole*/,
                                                   ::fixy::session::LabelWord word) noexcept {
        static_cast<void>(pole_words_test::g_values_follow.append(pole_words_test::stands_at_a_value_v<Next>)
                              .expect("the test sends fewer than eight words"));
        return pole_words_test::g_slots.append(std::to_underlying(word)).is_ok();
    }
    // The write of the marker of a token: it takes the token by move and
    // ends it, so the pole never lacks room.
    template <::foundation::effects::IsCtx Ctx, typename Brand>
    [[nodiscard]] static constexpr ::fixy::Option<
        ::foundation::permissions::Permission<pole_words_test::TokenTag, Brand>>
    write(Ctx const& /*ctx*/, Pole& /*pole*/,
          ::foundation::permissions::Permission<pole_words_test::TokenTag, Brand>&& token) noexcept {
        ::foundation::linear::drop(std::move(token));
        return ::fixy::none;
    }
    template <std::same_as<int> T, ::foundation::effects::IsCtx Ctx>
    [[nodiscard]] static constexpr ::fixy::Option<T> read(Ctx const& /*ctx*/, Pole& /*pole*/) noexcept {
        return pole_words_test::take_slot().match([](std::uint64_t slot) noexcept { return ::fixy::narrow<int>(slot); },
                                                  []() noexcept { return ::fixy::Option<int>{}; });
    }
    template <::foundation::effects::IsCtx Ctx>
    [[nodiscard]] static constexpr ::fixy::Option<::fixy::session::LabelWord> read_word(Ctx const& /*ctx*/,
                                                                                        Pole& /*pole*/) noexcept {
        return pole_words_test::take_slot().match(
            [](std::uint64_t slot) noexcept { return ::fixy::some(::fixy::session::LabelWord{slot}); },
            []() noexcept { return ::fixy::Option<::fixy::session::LabelWord>{}; });
    }
};
inline constexpr ::fixy::session::pole_table word_log_table{.table = ^^word_log_protocols};
inline constexpr ::fixy::session::transition::seal table_seal{.kind = ^^::fixy::session::pole_table, .count = 1};
}  // namespace fixy::session::pole_tables::pole_words_probe
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

using namespace pole_words_test;

using Ctx = ::fixy::TestRunnerCtx;

// The table moves the word, so each step over the pole takes the context.
static_assert(s::SelectsOnPole<WordLog::ProducerEnd, Ctx>);
static_assert(s::BranchesOnPole<WordLog::ConsumerEnd, Ctx>);
static_assert(s::SendsLabelWordToPole<s::Labelled<Hello, int>, s::End, WordLog::ProducerEnd, Ctx>);
static_assert(s::ReceivesLabelWordFromPole<s::Labelled<Hello, int>, s::End, WordLog::ConsumerEnd, Ctx>);
// A table that writes the marker of a token by move takes the token send of
// a pole.  The brand of the token stays in the scope that makes it.
void pole_takes_a_token_send() {
    auto root = ::foundation::permissions::mint_permission_root<TokenTag>();
    using Token = decltype(root);
    static_assert(s::SendsTokenToPole<Token, s::End, WordLog::TokenEnd, Ctx>);
    static_assert(!s::SendsTokenToPole<Token, s::End, WordLog::ProducerEnd, ::foundation::effects::Row<>>,
                  "a type that is no context names no write of the table");
    ::foundation::linear::drop(std::move(root));
}

void pole_moves_each_word(::fixy::TestRunnerCtx const& test) {
    const Ctx ctx{::foundation::effects::testing::test()};
    auto producer = s::SessionMintDoor::open_pole<s::DefaultAbandonmentPolicy>(ctx, WordLog::ProducerEnd{});
    auto consumer = s::SessionMintDoor::open_pole<s::DefaultAbandonmentPolicy>(ctx, WordLog::ConsumerEnd{});
    auto at_value = std::move(producer).select<0>(ctx);
    auto at_keyed = std::move(at_value).send(ctx, 5);
    auto at_keyed_value = std::move(at_keyed).send(ctx);
    auto producer_end = std::move(at_keyed_value).send(ctx, 7);
    std::move(producer_end).detach(s::detach_reason::TestInstrumentation{});
    CRUCIBLE_TEST_ASSERT(test, g_slots.size() == 4);

    int received = 0;
    std::move(consumer).branch(ctx, [&received, &ctx](auto branch) noexcept {
        using Head = typename decltype(branch)::protocol;
        if constexpr (std::is_same_v<Head, s::End>) {
            std::move(branch).detach(s::detach_reason::TestInstrumentation{});
        } else {
            auto [first, at_label] = std::move(branch).recv(ctx);
            auto at_label_value = std::move(at_label).recv(ctx);
            auto [second, at_end] = std::move(at_label_value).recv(ctx);
            received = first * 10 + second;
            std::move(at_end).detach(s::detach_reason::TestInstrumentation{});
        }
    });
    CRUCIBLE_TEST_ASSERT(test, received == 57);
    CRUCIBLE_TEST_ASSERT(test, g_slots.size() == 0);

    // The table learns the position after each word: a send of a value after the position
    // of the branch and after the label, and the end after the word of the other branch.
    auto ending = s::SessionMintDoor::open_pole<s::DefaultAbandonmentPolicy>(ctx, WordLog::ProducerEnd{});
    std::move(ending).select<1>(ctx).detach(s::detach_reason::TestInstrumentation{});
    ::fixy::FixedList<bool, 8> follows{};
    for (::fixy::Index<3> const word : ::fixy::IndexRange<3>{})
        static_cast<void>(follows.append(word.raw() != 2).expect("the list holds eight words"));
    CRUCIBLE_TEST_ASSERT(test, g_values_follow == follows);
    CRUCIBLE_TEST_ASSERT(test, take_slot() == ::fixy::some(std::uint64_t{1}));
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    pole_takes_a_token_send();
    pole_moves_each_word(test);
    ::fixy::check::pass(test, "test_session_pole_words: PASSED\n");
    return 0;
}
