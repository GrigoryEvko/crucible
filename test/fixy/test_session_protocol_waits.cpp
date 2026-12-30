// The waits of the channel of a protocol (fixy/session/ProtocolChannel.h) whose sides are late
// on purpose.  A side that waits naps on its word, and each step of the other side that can end
// the wait notifies that word.

#include "session_protocol_rig.h"

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/session/ProtocolChannel.h>
#include <foundation/os/WaitEngine.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace protocol_channel_test {
namespace {

constexpr std::uint64_t kLateRounds = 20;

// Lets some milliseconds pass, so the other side ends its spin and naps.
void be_late() noexcept {
    ::foundation::os::Doze doze{};
    while (doze.count_sleeps() < 6)
        static_cast<void>(doze.step());
}

// The wakes that the other side paid for the waits of the side of the handle.
template <class Handle>
[[nodiscard]] std::uint64_t wakes_of(Handle const& handle) noexcept {
    using Pole = std::remove_cvref_t<decltype(handle.resource())>;
    return s::pole_table_t<Pole>::wait_word(handle.resource())->count_wakes();
}

// Each side is late before each message, and counts the wakes of its own word.
struct AskLate final {
    CountsRef wakes;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        for (std::uint64_t number = 0; number < kLateRounds; ++number) {
            be_late();
            auto waits = std::move(head).template select<0>(ctx).send(ctx, question_at(number));
            auto [answer, next] = std::move(waits).recv(ctx);
            static_cast<void>(answer);
            head = std::move(next);
        }
        wakes->asker.store_release(wakes_of(std::as_const(head)));
        return std::move(head).template select<1>(ctx);
    }
};
struct AnswerLate final {
    CountsRef wakes;

    template <class Head, class View, class Ctx>
    [[nodiscard]] auto operator()(Head head, View const& /*view*/, Ctx const& ctx) noexcept {
        auto at_end = serve(std::move(head), ctx, [&ctx](auto asked) noexcept {
            auto [question, answers] = std::move(asked).recv(ctx);
            be_late();
            return std::move(answers).send(ctx, answer_to(question));
        });
        wakes->answerer.store_release(wakes_of(std::as_const(at_end)));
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
        wakes->asker.store_release(wakes_of(std::as_const(head)));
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

// Each message of a late side ends a nap of the other side.  With no notify after a send, each
// count of the dialog stays at zero, and the time of the nap alone ends each wait.
void test_a_late_message_wakes_the_other_side(::fixy::TestRunnerCtx const& test) {
    Counts wakes{};
    run_channel<Dialog>(AskLate{::fixy::to(wakes)}, AnswerLate{::fixy::to(wakes)});
    CRUCIBLE_TEST_ASSERT(test, wakes.asker.load_acquire() >= 1);
    CRUCIBLE_TEST_ASSERT(test, wakes.answerer.load_acquire() >= 1);
}

// Each late receive makes room, and it ends a nap of the sender.
void test_late_room_wakes_the_sender(::fixy::TestRunnerCtx const& test) {
    Counts counts{};
    run_channel<Stream>(PourPastTheRoom{::fixy::to(counts)}, DrainLate{::fixy::to(counts)});
    CRUCIBLE_TEST_ASSERT(test, counts.asker.load_acquire() >= 1);
    CRUCIBLE_TEST_ASSERT(test, counts.answerer.load_acquire() == s::kMostStreamItems + kLateRounds);
}

}  // namespace
}  // namespace protocol_channel_test

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    protocol_channel_test::test_a_late_message_wakes_the_other_side(test);
    protocol_channel_test::test_late_room_wakes_the_sender(test);
    ::fixy::check::pass(test, "test_session_protocol_waits: PASSED\n");
    return 0;
}
