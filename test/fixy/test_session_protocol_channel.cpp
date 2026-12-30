// The channel that comes from its protocol (fixy/session/ProtocolChannel.h): the lines that
// each protocol gets, and the values and the words that both sides see over them.

#include "session_protocol_rig.h"

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/session/Projection.h>
#include <fixy/session/ProtocolChannel.h>

#include <foundation/core/WorkChain.h>

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace protocol_channel_test {

using ::foundation::core::WorkSteps;

// The labels of the answers.  A label has a declared name in a named namespace.
struct Accepted {};
struct Refused {};

namespace {

// ── The protocols beside the dialog and the stream of the rig ────────

struct Refusal {
    std::uint32_t reason = 0;
    [[nodiscard]] bool operator==(Refusal const&) const noexcept = default;
};

// An answer or a refusal, each with its label.
using Labels = s::Loop<s::Select<s::Send<Question, s::Offer<s::Recv<s::Labelled<Accepted, Answer>, s::Continue>,
                                                            s::Recv<s::Labelled<Refused, Refusal>, s::Continue>>>,
                                 s::End>>;
// Two questions before each answer.
using Pairs = s::Loop<s::Select<s::Send<Question, s::Send<Question, s::Recv<Answer, s::Continue>>>, s::End>>;

// ── The lines that each protocol gets ────────────────────────────────

static_assert(s::is_dialog_v<Dialog> && s::is_dialog_v<Labels> && !s::is_dialog_v<Pairs> && !s::is_dialog_v<Stream>);
// A value alone travels bare, a word alone is a word, and the others share a message.
static_assert(std::same_as<s::sent_message_t<s::Send<Question, s::End>>, Question>);
static_assert(std::same_as<s::received_message_t<Dialog>, Answer>);
// A word and the type of its value are one number of eight bytes.
static_assert(sizeof(s::sent_message_t<Dialog>) == 8 + sizeof(Question));
static_assert(sizeof(s::received_message_t<Labels>) == 8 + sizeof(Answer));
static_assert(std::same_as<s::received_message_t<Labels>, s::sent_message_t<s::dual_of_t<Labels>>>);
static_assert(s::is_dialog_v<Labels> && s::ChannelCarriesProtocol<Labels>);
static_assert(std::same_as<s::sent_message_t<s::Loop<s::Select<s::Continue, s::End>>>, s::LabelWord>);
static_assert(std::is_void_v<s::received_message_t<Stream>>);

// ── The bodies ───────────────────────────────────────────────────────

constexpr std::uint64_t kMessages = 4000;

[[nodiscard]] constexpr Refusal refusal_of(Question question) noexcept {
    return {.reason = ::fixy::wrapping_narrow<std::uint32_t>(question.number + 9)};
}

// Each body counts the right messages that its side saw.

// Asks kMessages questions, and counts the right answers.
struct AskEach final {
    CountsRef right;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        std::uint64_t count = 0;
        for (std::uint64_t number = 0; number < kMessages; ++number) {
            Question const question = question_at(number);
            auto waits = std::move(head).template select<0>(ctx).send(ctx, question);
            auto [answer, next] = std::move(waits).recv(ctx);
            if (answer == answer_to(question)) ++count;
            head = std::move(next);
        }
        right->asker.store_release(count);
        return std::move(head).template select<1>(ctx);
    }
};

// Answers each question until the asker ends.
struct AnswerEach final {
    CountsRef right;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        std::uint64_t count = 0;
        auto at_end = serve(std::move(head), ctx, [&ctx, &count](auto asked) noexcept {
            auto [question, answers] = std::move(asked).recv(ctx);
            if (question == question_at(count)) ++count;
            return std::move(answers).send(ctx, answer_to(question));
        });
        right->answerer.store_release(count);
        return at_end;
    }
};

// Answers each question, and refuses each third one with the other label.
struct Judge final {
    CountsRef right;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        std::uint64_t count = 0;
        auto at_end = serve(std::move(head), ctx, [&ctx, &count](auto asked) noexcept -> Head {
            auto [question, judges] = std::move(asked).recv(ctx);
            if (question == question_at(count)) ++count;
            if (question.number % 5 == 2)
                return std::move(judges).template select<1>(ctx).send(ctx, refusal_of(question));
            return std::move(judges).template select<0>(ctx).send(ctx, answer_to(question));
        });
        right->answerer.store_release(count);
        return at_end;
    }
};

// Asks kMessages questions, and takes an answer or a refusal for each one.
struct AskJudge final {
    CountsRef right;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        std::uint64_t count = 0;
        for (std::uint64_t number = 0; number < kMessages; ++number) {
            Question const question = question_at(number);
            auto waits = std::move(head).template select<0>(ctx).send(ctx, question);
            head = std::move(waits).branch(ctx, [&ctx, &count, question](auto entered) noexcept -> Head {
                auto [value, next] = std::move(entered).recv(ctx);
                if constexpr (std::same_as<decltype(value), Answer>) {
                    if (question.number % 5 != 2 && value == answer_to(question)) ++count;
                } else {
                    if (question.number % 5 == 2 && value == refusal_of(question)) ++count;
                }
                return std::move(next);
            });
        }
        right->asker.store_release(count);
        return std::move(head).template select<1>(ctx);
    }
};

// Asks two questions at a time.
struct AskPairs final {
    CountsRef right;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        std::uint64_t count = 0;
        for (std::uint64_t number = 0; number < kMessages; number += 2) {
            auto second = std::move(head).template select<0>(ctx).send(ctx, question_at(number));
            auto waits = std::move(second).send(ctx, question_at(number + 1));
            auto [answer, next] = std::move(waits).recv(ctx);
            if (answer == Answer{.number = number, .square = question_at(number + 1).number}) count += 2;
            head = std::move(next);
        }
        right->asker.store_release(count);
        return std::move(head).template select<1>(ctx);
    }
};
struct AnswerPairs final {
    CountsRef right;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        std::uint64_t count = 0;
        auto at_end = serve(std::move(head), ctx, [&ctx, &count](auto asked) noexcept {
            auto [first, waits] = std::move(asked).recv(ctx);
            auto [second, answers] = std::move(waits).recv(ctx);
            std::uint64_t const number = count;
            if (first == question_at(number) && second == question_at(number + 1)) count += 2;
            return std::move(answers).send(ctx, Answer{.number = number, .square = second.number});
        });
        right->answerer.store_release(count);
        return at_end;
    }
};

// Sends each question with no answer.
struct Pour final {
    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        for (std::uint64_t number = 0; number < kMessages; ++number)
            head = std::move(head).template select<0>(ctx).send(ctx, question_at(number));
        return std::move(head).template select<1>(ctx);
    }
};
struct Drain final {
    CountsRef right;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        std::uint64_t count = 0;
        auto at_end = serve(std::move(head), ctx, [&ctx, &count](auto entered) noexcept {
            auto [question, next] = std::move(entered).recv(ctx);
            if (question == question_at(count)) ++count;
            return std::move(next);
        });
        right->answerer.store_release(count);
        return at_end;
    }
};

// The answerer that states the work of a question.  The words stay the same with a wrong
// count.
struct AnswerWithWork final {
    AnswerEach body;

    [[nodiscard]] static constexpr WorkSteps work_of(Question const& question) noexcept {
        return WorkSteps{question.number % 7 * 40};
    }
    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& view, Ctx const& ctx) noexcept {
        return body(std::move(head), view, ctx);
    }
};
static_assert(s::StatesWork<AnswerWithWork, Question> && !s::StatesWork<AnswerWithWork, Answer>);
static_assert(!s::StatesWork<AnswerEach, Question>);

// ── The runs ─────────────────────────────────────────────────────────

template <class Proto, class SelfBody, class PeerBody>
void run_counted(::fixy::TestRunnerCtx const& test, std::uint64_t answers) {
    Counts right{};
    if constexpr (std::is_empty_v<SelfBody>) {
        run_channel<Proto>(SelfBody{}, PeerBody{::fixy::to(right)});
    } else {
        run_channel<Proto>(SelfBody{::fixy::to(right)}, PeerBody{::fixy::to(right)});
    }
    CRUCIBLE_TEST_ASSERT(test, right.asker.load_acquire() == answers);
    CRUCIBLE_TEST_ASSERT(test, right.answerer.load_acquire() == kMessages);
}

}  // namespace
}  // namespace protocol_channel_test

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    using namespace protocol_channel_test;
    run_counted<Dialog, AskEach, AnswerEach>(test, kMessages);
    run_counted<Dialog, AskEach, AnswerWithWork>(test, kMessages);
    run_counted<Labels, AskJudge, Judge>(test, kMessages);
    run_counted<Pairs, AskPairs, AnswerPairs>(test, kMessages);
    run_counted<Stream, Pour, Drain>(test, 0);
    ::fixy::check::pass(test, "test_session_protocol_channel: PASSED\n");
    return 0;
}
