// The receive with a stop test of fixy/session/Handle.h.
//
// A receive with a stop test tests the stop before each try of a polling
// read.  When the stop test reports first, the result holds the handle at the
// same Recv in a Stopped, and the caller receives through it later.  When a
// value comes first, the result holds what the receive with no stop test
// gives: a Record of the value and the handle at the continuation, or the
// handle at the value step of a keyed message.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Projection.h>

#include <foundation/core/OneOf.h>

#include <cstddef>
#include <utility>

// A label key needs a stable identity, so the keys stand outside the unnamed
// namespace.
namespace test_session_recv_stop_keys {
struct Carol {};
struct Ping {};
}  // namespace test_session_recv_stop_keys

namespace {

namespace s = ::fixy::session;
using test_session_recv_stop_keys::Carol;
using test_session_recv_stop_keys::Ping;

// A box that one value and one word can wait in.  A read takes the value or
// the word when the box holds one, and counts each try.
struct Box {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::FixedList<int, 1> values{};
    ::fixy::FixedList<s::LabelWord, 1> words{};
    int tries = 0;
};

struct TakeValue {
    [[nodiscard]] ::fixy::Option<int> operator()(Box& box) const noexcept {
        ++box.tries;
        return box.values.take_last();
    }
};
struct TakeWord {
    [[nodiscard]] ::fixy::Option<s::LabelWord> operator()(Box& box) const noexcept {
        ++box.tries;
        return box.words.take_last();
    }
};

// A stop test that reports at its call number `at`, and counts its calls in
// `calls`.
[[nodiscard]] auto stop_at(int& calls, int at) noexcept {
    return [&calls, at]() noexcept { return ++calls == at; };
}

using Value = s::Recv<int, s::End>;
using Keyed = s::Recv<s::PeerMsg<Carol, Ping, int>, s::End>;

// The box is empty, and the stop test reports at its third call.  The read
// tried twice, and the handle comes back at the same Recv.  The box then gets
// a value, and the next receive with a stop test that never reports gives
// the value and the handle at End.
[[nodiscard]] int value_stops_then_arrives(::fixy::TestRunnerCtx const& test) {
    int calls = 0;
    auto head = s::mint_session<Value>(test, Box{});
    using AtRecv = decltype(head);
    using Landed = decltype(s::HandleFactory::recv(std::declval<AtRecv>(), TakeValue{}));
    auto first = s::HandleFactory::recv(std::move(head), TakeValue{}, stop_at(calls, 3));
    auto stopped = std::move(first).template expect<s::Stopped<AtRecv>>("the stop test reported first").handle;
    const int tries_at_stop = stopped.resource().tries;
    static_cast<void>(stopped.resource().values.append(7).expect("the box is empty"));
    int more_calls = 0;
    auto second = s::HandleFactory::recv(std::move(stopped), TakeValue{}, stop_at(more_calls, 100));
    auto [value, at_end] = std::move(second).template expect<Landed>("the value came first");
    const Box box = std::move(at_end).close();
    if (tries_at_stop != 2 || calls != 3) return 3;
    if (value != 7 || box.tries != 3 || more_calls != 1) return 4;
    return 0;
}

// The same for the label word of a keyed message: the stop test reports at
// its first call, so the read never tries.  Then the word and the value come.
[[nodiscard]] int keyed_stops_then_arrives(::fixy::TestRunnerCtx const& test) {
    int calls = 0;
    auto head = s::mint_session<Keyed>(test, Box{});
    using AtRecv = decltype(head);
    using Landed = decltype(s::HandleFactory::recv(std::declval<AtRecv>(), TakeWord{}));
    auto first = s::HandleFactory::recv(std::move(head), TakeWord{}, stop_at(calls, 1));
    auto stopped = std::move(first).template expect<s::Stopped<AtRecv>>("the stop test reported first").handle;
    const int tries_at_stop = stopped.resource().tries;
    static_cast<void>(stopped.resource().words.append(s::step_wire_word_v<Keyed>).expect("the box is empty"));
    static_cast<void>(stopped.resource().values.append(5).expect("the box is empty"));
    int more_calls = 0;
    auto second = s::HandleFactory::recv(std::move(stopped), TakeWord{}, stop_at(more_calls, 100));
    auto at_value = std::move(second).template expect<Landed>("the word came first");
    auto [value, at_end] = std::move(at_value).recv(TakeValue{});
    static_cast<void>(std::move(at_end).close());
    if (tries_at_stop != 0 || calls != 1) return 13;
    if (value != 5) return 14;
    return 0;
}

}  // namespace

int main() {
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    CRUCIBLE_TEST_ASSERT(test, value_stops_then_arrives(test) == 0);
    CRUCIBLE_TEST_ASSERT(test, keyed_stops_then_arrives(test) == 0);
    ::fixy::check::pass(test, "test_session_recv_stop: a receive with a stop test gives the handle back or the "
                              "value\n");
    return 0;
}
