// The waits of the channel of a protocol (fixy/session/ProtocolChannel.h) whose sides are late
// on purpose.  A side whose context owns Div naps on a word while it waits, and each step of
// the other side that can end the wait notifies the word of that wait.  A side with no Div
// never sleeps.

#include "session_protocol_rig.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Cgroup.h>
#include <fixy/session/ProtocolChannel.h>
#include <foundation/Platform.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace protocol_channel_test {
namespace {

constexpr std::uint64_t kLateRounds = 20;

// Lets some milliseconds pass, so the other side ends its spin and naps.
void be_late() noexcept {
    auto const keep = []() noexcept { return ::foundation::os::KeepsOutbox{"a side of the test frees nothing"}; };
    ::foundation::os::Doze doze{};
    while (doze.count_sleeps() < 6)
        static_cast<void>(doze.step(keep));
}

// The words on which the side of the handle naps while it waits for a message, and for room.
template <class Handle>
[[nodiscard]] s::WaitWordRef message_word_of(Handle const& handle) noexcept {
    using Pole = std::remove_cvref_t<decltype(handle.resource())>;
    return s::pole_table_t<Pole>::wait_word(handle.resource());
}
template <class Handle>
[[nodiscard]] s::WaitWordRef room_word_of(Handle const& handle) noexcept {
    using Pole = std::remove_cvref_t<decltype(handle.resource())>;
    return s::pole_table_t<Pole>::room_word(handle.resource());
}

// What a side of a late dialog counts of its own word: the wakes that the other side paid, its
// own naps, or one when its next wait would start with a spin.
enum class Counted : std::uint8_t {
    wakes,
    naps,
    next_spin
};
template <Counted What>
[[nodiscard]] std::uint64_t count_of(s::WaitWordRef word) noexcept {
    if constexpr (What == Counted::wakes) {
        return word->count_wakes();
    } else if constexpr (What == Counted::naps) {
        return word->count_naps();
    } else {
        return word->guess().should_spin() ? 1 : 0;
    }
}

// Each side is late before each message, and counts at its own word.
template <Counted What>
struct AskLate final {
    CountsRef counts;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        for (std::uint64_t number = 0; number < kLateRounds; ++number) {
            be_late();
            auto waits = std::move(head).template select<0>(ctx).send(ctx, question_at(number));
            auto [answer, next] = std::move(waits).recv(ctx);
            static_cast<void>(answer);
            head = std::move(next);
        }
        counts->asker.store_release(count_of<What>(message_word_of(std::as_const(head))));
        return std::move(head).template select<1>(ctx);
    }
};
template <Counted What>
struct AnswerLate final {
    CountsRef counts;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        auto at_end = serve(std::move(head), ctx, [&ctx](auto asked) noexcept {
            auto [question, answers] = std::move(asked).recv(ctx);
            be_late();
            return std::move(answers).send(ctx, answer_to(question));
        });
        counts->answerer.store_release(count_of<What>(message_word_of(std::as_const(at_end))));
        return at_end;
    }
};

// Fills the ring of a stream and waits for room, which a late receive makes.
struct PourPastTheRoom final {
    CountsRef wakes;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        for (std::uint64_t number = 0; number < s::kMostStreamItems + kLateRounds; ++number)
            head = std::move(head).template select<0>(ctx).send(ctx, question_at(number));
        wakes->asker.store_release(room_word_of(std::as_const(head))->count_wakes());
        return std::move(head).template select<1>(ctx);
    }
};
struct DrainLate final {
    CountsRef wakes;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        std::uint64_t count = 0;
        auto at_end = serve(std::move(head), ctx, [&ctx, &count](auto entered) noexcept {
            if (count++ < kLateRounds) be_late();
            auto [question, next] = std::move(entered).recv(ctx);
            static_cast<void>(question);
            return std::move(next);
        });
        wakes->answerer.store_release(count);
        return at_end;
    }
};

// Questions that fit their ring, and then one answer.
using StreamThenAnswer = s::Loop<s::Select<s::Send<Question, s::Continue>, s::Recv<Answer, s::End>>>;

template <class Handle>
struct SendsAnswer : std::false_type {};
template <class Next, class Resource, class Loop, class Policy, class Set>
struct SendsAnswer<s::SessionHandle<s::Send<Answer, Next>, Resource, Loop, Policy, Set>> : std::true_type {};

// Pours the questions and waits for the answer.  It counts the wakes at its word for a message,
// and the wakes at its word for room.
struct PourAndWait final {
    CountsRef wakes;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        for (std::uint64_t number = 0; number < kLateRounds; ++number)
            head = std::move(head).template select<0>(ctx).send(ctx, question_at(number));
        auto waits = std::move(head).template select<1>(ctx);
        auto [answer, at_end] = std::move(waits).recv(ctx);
        static_cast<void>(answer);
        wakes->asker.store_release(message_word_of(std::as_const(at_end))->count_wakes());
        wakes->answerer.store_release(room_word_of(std::as_const(at_end))->count_wakes());
        return std::move(at_end);
    }
};
// Takes each question late, and then answers one time.
struct DrainLateAndAnswer final {
    template <class Head, class View, class Ctx>
    [[nodiscard]] end_of_t<Head> operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        using Ended = end_of_t<Head>;
        using Round = ::fixy::OneOf<Head, Ended>;
        while (true) {
            be_late();
            Round round = std::move(head).branch(ctx, [&ctx](auto entered) noexcept -> Round {
                if constexpr (SendsAnswer<decltype(entered)>::value) {
                    return Round{std::move(entered).send(ctx, Answer{})};
                } else {
                    auto [question, next] = std::move(entered).recv(ctx);
                    static_cast<void>(question);
                    return Round{std::move(next)};
                }
            });
            if (round.template is<Ended>()) return std::move(round).template expect<Ended>("the stream ended");
            head = std::move(round).template expect<Head>("the stream goes on");
        }
    }
};

// Waits for an answer with a stop test that reports after the first nap.  The count then says
// if the wait took its mark back: 1 for a marked word, and 2 for a word with no mark.
struct StopAfterOneNap final {
    CountsRef counts;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        auto waits = std::move(head).template select<0>(ctx).send(ctx, question_at(0));
        using AtRecv = decltype(waits);
        s::WaitWordRef const word = message_word_of(std::as_const(waits));
        auto ended = s::HandleFactory::recv(std::move(waits), ctx,
                                            [word]() noexcept -> bool { return word->count_naps() != 0; });
        auto stopped = std::move(ended).template expect<s::Stopped<AtRecv>>("the stop test ends the wait").handle;
        counts->asker.store_release(word->is_marked() ? 1U : 2U);
        auto [answer, next] = std::move(stopped).recv(ctx);
        counts->answerer.store_release(answer.number);
        return std::move(next).template select<1>(ctx);
    }
};
// Answers only after the wait of the asker stopped.
struct AnswerAfterTheStop final {
    CountsRef counts;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        return serve(std::move(head), ctx, [&ctx, &stopped = counts->asker](auto asked) noexcept {
            auto [question, answers] = std::move(asked).recv(ctx);
            while (stopped.load_acquire() == 0)
                CRUCIBLE_SPIN_PAUSE;
            return std::move(answers).send(ctx, answer_to(question));
        });
    }
};

// The CPU allowance that the process holds, and the one that its cgroup gives.
[[nodiscard]] ::fixy::Option<::foundation::os::CpuAllowance>
held_allowance(::fixy::TestRunnerCtx const& test) noexcept {
    return ::foundation::os::cpu_allowance_of_process(test.cap().nondet);
}
[[nodiscard]] ::foundation::os::CpuAllowance allowance_of_the_cgroup() noexcept {
    using ::foundation::os::CpuAllowance;
    ::fixy::InitLoadCtx const reads{::foundation::effects::testing::init()};
    return ::fixy::cgroup::is_cpu_limited(reads) ? CpuAllowance::limited : CpuAllowance::each_cpu;
}

// Each message of a late side ends a nap of the other side.  With no notify after a send, each
// count of the dialog stays at zero, and the time of the nap alone ends each wait.  The first
// conversation whose sides can sleep reads the CPU allowance of the process.
void test_a_late_message_wakes_the_other_side(::fixy::TestRunnerCtx const& test) {
    Counts wakes{};
    CRUCIBLE_TEST_ASSERT(test, held_allowance(test).is_none());
    run_channel<Dialog, NapCtx>(AskLate<Counted::wakes>{::fixy::to(wakes)},
                                AnswerLate<Counted::wakes>{::fixy::to(wakes)});
    ::foundation::os::CpuAllowance const given = allowance_of_the_cgroup();
    CRUCIBLE_TEST_ASSERT(test, held_allowance(test).is_some_and(
                                   [given](::foundation::os::CpuAllowance held) noexcept { return held == given; }));
    CRUCIBLE_TEST_ASSERT(test, wakes.asker.load_acquire() >= 1);
    CRUCIBLE_TEST_ASSERT(test, wakes.answerer.load_acquire() >= 1);
}

// The sides of a fork whose context owns no Div wait as long, and no one of them sleeps.  So
// this conversation reads no CPU allowance.
void test_a_side_with_no_div_never_naps(::fixy::TestRunnerCtx const& test) {
    Counts naps{};
    run_channel<Dialog, ForkCtx>(AskLate<Counted::naps>{::fixy::to(naps)}, AnswerLate<Counted::naps>{::fixy::to(naps)});
    CRUCIBLE_TEST_ASSERT(test, held_allowance(test).is_none());
    CRUCIBLE_TEST_ASSERT(test, naps.asker.load_acquire() == 0);
    CRUCIBLE_TEST_ASSERT(test, naps.answerer.load_acquire() == 0);
}

// After some messages that came milliseconds late, each side naps at once in its next wait.
void test_late_messages_end_the_spin_of_a_wait(::fixy::TestRunnerCtx const& test) {
    Counts spins{};
    run_channel<Dialog, NapCtx>(AskLate<Counted::next_spin>{::fixy::to(spins)},
                                AnswerLate<Counted::next_spin>{::fixy::to(spins)});
    CRUCIBLE_TEST_ASSERT(test, spins.asker.load_acquire() == 0);
    CRUCIBLE_TEST_ASSERT(test, spins.answerer.load_acquire() == 0);
}

// Each late receive makes room, and it ends a nap of the sender.
void test_late_room_wakes_the_sender(::fixy::TestRunnerCtx const& test) {
    Counts counts{};
    run_channel<Stream, NapCtx>(PourPastTheRoom{::fixy::to(counts)}, DrainLate{::fixy::to(counts)});
    CRUCIBLE_TEST_ASSERT(test, counts.asker.load_acquire() >= 1);
    CRUCIBLE_TEST_ASSERT(test, counts.answerer.load_acquire() == s::kMostStreamItems + kLateRounds);
}

// A side that poured its stream and waits for the answer naps through each late receive of its
// peer.  Only the answer wakes it.
void test_a_receive_wakes_no_side_that_waits_for_a_message(::fixy::TestRunnerCtx const& test) {
    static_assert(kLateRounds < s::kMostStreamItems, "the stream fits its ring, so the side never waits for room");
    Counts wakes{};
    run_channel<StreamThenAnswer, NapCtx>(PourAndWait{::fixy::to(wakes)}, DrainLateAndAnswer{});
    CRUCIBLE_TEST_ASSERT(test, wakes.asker.load_acquire() <= 1);
    CRUCIBLE_TEST_ASSERT(test, wakes.answerer.load_acquire() == 0);
}

// A stop test ends a wait during its naps, and the wait takes its mark back.
void test_a_stop_ends_a_wait_that_naps(::fixy::TestRunnerCtx const& test) {
    Counts counts{};
    run_channel<Dialog, NapCtx>(StopAfterOneNap{::fixy::to(counts)}, AnswerAfterTheStop{::fixy::to(counts)});
    CRUCIBLE_TEST_ASSERT(test, counts.asker.load_acquire() == 2);
    CRUCIBLE_TEST_ASSERT(test, counts.answerer.load_acquire() == question_at(0).number);
}

}  // namespace
}  // namespace protocol_channel_test

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    protocol_channel_test::test_a_side_with_no_div_never_naps(test);
    protocol_channel_test::test_a_late_message_wakes_the_other_side(test);
    protocol_channel_test::test_late_messages_end_the_spin_of_a_wait(test);
    protocol_channel_test::test_late_room_wakes_the_sender(test);
    protocol_channel_test::test_a_receive_wakes_no_side_that_waits_for_a_message(test);
    protocol_channel_test::test_a_stop_ends_a_wait_that_naps(test);
    ::fixy::check::pass(test, "test_session_protocol_waits: PASSED\n");
    return 0;
}
