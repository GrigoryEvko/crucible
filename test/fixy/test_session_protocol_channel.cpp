// The channel that comes from its protocol (fixy/session/ProtocolChannel.h): the lines that
// each protocol gets, and the values and the words that both sides see over them.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/session/Projection.h>
#include <fixy/session/ProtocolChannel.h>

#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/core/WorkChain.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;
namespace s = ::fixy::session;
using ::foundation::core::WorkSteps;

// The tags of the fork: the self side is the left child, and the peer is the right one.
namespace fork_tags {
struct Left;
struct Right;
struct Whole {
    using permission_row = eff::Row<>;
    using permission_split = perm::split_into<Left, Right>;
};
struct Left {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
}  // namespace fork_tags

}  // namespace

namespace protocol_channel_test {

// The labels of the answers.  A label has a declared name in a named namespace.
struct Accepted {};
struct Refused {};

namespace {

using ForkCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;

// Runs the two bodies over the channel of the protocol.
template <class Proto, class SelfBody, class PeerBody>
void run_channel(SelfBody self_body, PeerBody peer_body) {
    ForkCtx const ctx{eff::testing::bg()};
    auto back = s::mint_forked_channel<Proto, fork_tags::Left, fork_tags::Right>(
        ctx, perm::mint_permission_root<fork_tags::Whole>(), std::move(self_body), std::move(peer_body));
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
}

// ── The protocols ────────────────────────────────────────────────────

struct Question {
    std::uint64_t number = 0;
    [[nodiscard]] bool operator==(Question const&) const noexcept = default;
};
struct Answer {
    std::uint64_t number = 0;
    std::uint64_t square = 0;
    [[nodiscard]] bool operator==(Answer const&) const noexcept = default;
};
struct Refusal {
    std::uint32_t reason = 0;
    [[nodiscard]] bool operator==(Refusal const&) const noexcept = default;
};

// Questions and answers until the asker ends.
using Dialog = s::Loop<s::Select<s::Send<Question, s::Recv<Answer, s::Continue>>, s::End>>;
// An answer or a refusal, each with its label.
using Labels = s::Loop<s::Select<s::Send<Question, s::Offer<s::Recv<s::Labelled<Accepted, Answer>, s::Continue>,
                                                            s::Recv<s::Labelled<Refused, Refusal>, s::Continue>>>,
                                 s::End>>;
// Two questions before each answer.
using Pairs = s::Loop<s::Select<s::Send<Question, s::Send<Question, s::Recv<Answer, s::Continue>>>, s::End>>;
// Questions with no answer.
using Stream = s::Loop<s::Select<s::Send<Question, s::Continue>, s::End>>;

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

[[nodiscard]] constexpr Answer answer_to(Question question) noexcept {
    return {.number = question.number, .square = question.number * question.number};
}
[[nodiscard]] constexpr Refusal refusal_of(Question question) noexcept {
    return {.reason = ::fixy::wrapping_narrow<std::uint32_t>(question.number + 9)};
}
[[nodiscard]] constexpr Question question_at(std::uint64_t number) noexcept { return {.number = number * 3 + 1}; }

// The handle at the end of the session of a handle.
template <class Handle>
struct EndOf;
template <class Proto, class Resource, class Loop, class Policy, class Set>
struct EndOf<s::SessionHandle<Proto, Resource, Loop, Policy, Set>> {
    using type = s::SessionHandle<s::End, Resource, Loop, Policy, Set>;
};
template <class Handle>
using end_of_t = typename EndOf<Handle>::type;

// Runs the body of a loop until the peer ends it.  The step takes the handle of a branch that
// goes on, and gives the handle of the next round.
template <class Head, class Ctx, class Step>
[[nodiscard]] end_of_t<Head> serve(Head head, Ctx const& ctx, Step step) noexcept {
    using Ended = end_of_t<Head>;
    using Round = ::fixy::OneOf<Head, Ended>;
    while (true) {
        Round round = std::move(head).branch(ctx, [&step](auto entered) noexcept -> Round {
            if constexpr (std::same_as<decltype(entered), Ended>) {
                return Round{std::move(entered)};
            } else {
                return Round{step(std::move(entered))};
            }
        });
        if (round.template is<Ended>()) return std::move(round).template expect<Ended>("the peer ended the loop");
        head = std::move(round).template expect<Head>("the loop goes on");
    }
}

// The right messages that the two sides saw.  Each count has one writer, and the test reads
// it after the join.
struct CountsBrand {};
struct Counts : ::foundation::Pinned<Counts> {
    using brand_type = CountsBrand;
    ::fixy::Atomic<std::uint64_t> asker{0};
    ::fixy::Atomic<std::uint64_t> answerer{0};
};
using CountsRef = ::fixy::Ref<Counts, CountsBrand>;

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
