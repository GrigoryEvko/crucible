// The instructions of the constant-time forms, one step at a time on the
// processor, for many secrets.
//
// Each form runs with the trap flag set (step_isolated of isolated_call.h).
// The processor then raises SIGTRAP after each instruction, and the handler
// keeps the address of the next one.  Each secret must give the same list of
// addresses, so no branch of the compiled body depends on a secret.  The
// taint test of this directory proves more, but valgrind decodes no
// AVX-512.  This test runs at each x86-64 level that the host has.
//
// The test reads no address of a memory access.  So it does not see a table
// lookup at an index that depends on a secret, and it does not see an
// instruction whose time depends on its operands.  The taint test sees such a
// lookup up to x86-64-v3.  At x86-64-v4 only a recorder of the memory
// accesses sees it, such as a model of the processor that logs each load.
//
// The control is a compare that returns at the first difference.  The test
// fails when the control gives one list of addresses, so it cannot pass on a
// trace that holds nothing.

#include "isolated_call.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Secret.h>
#include <fixy/SipHash.h>
#include <fixy/Tags.h>
#include <fixy/check/Check.h>
#include <fixy/os/SignalTesting.h>
#include <fixy/session/Classified.h>
#include <foundation/core/ConstantTime.h>
#include <foundation/core/SipHash.h>
#include <foundation/core/Zeroize.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/SignalDoor.h>
#include <foundation/reflect/Mix.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace ct = ::foundation::core::ct;
namespace os = ::foundation::os;
using ::fixy::check::Tally;

inline constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
inline constexpr std::size_t kSecrets = 24;
inline constexpr std::size_t kSecretBytes = 1024;
inline constexpr std::size_t kLongestTrace = 16384;
inline constexpr std::size_t kMessageBytes = 40;

using SecretBytes = ::fixy::FixedArray<std::byte, kSecretBytes>;

// The input and the output of a form.  Each form writes its result into
// result, so the compiler keeps the work.
struct TraceState {
    SecretBytes secret{};
    std::uint64_t result = 0;
};

// The trace of one call.  The first call of a form writes the addresses, and
// each later call compares with them.  The handler runs on the thread that
// the trap stopped, so no other thread reads the trace.
struct Trace {
    ::fixy::FixedArray<std::uint64_t, kLongestTrace> addresses{};
    std::size_t length = 0;
    std::size_t steps = 0;
    bool is_first = true;
    bool is_same = true;

    void note(std::uint64_t address) noexcept {
        ::fixy::Index<kLongestTrace>::check(steps).match(
            [this, address](::fixy::Index<kLongestTrace> const at) noexcept {
                if (is_first) {
                    addresses.set(at, address);
                } else if (addresses.at(at) != address) {
                    is_same = false;
                }
            },
            [this]() noexcept { is_same = false; });
        ++steps;
    }
};

[[nodiscard]] Trace& trace_of_form() noexcept {
    static Trace trace{};
    return trace;
}

// The kernel gives the address of the next instruction in the first field of
// the record of a step.
void note_step(os::SignalNumber /*number*/, os::SignalInfo const& info, os::SignalContext& /*context*/) noexcept {
    trace_of_form().note(info.fields[0]);
}

// The secret of a round.  An even round holds two equal halves of the first
// 2 * half bytes, and each second one of them has one bit that differs, at a
// position that moves with the round.  An odd round holds unequal halves.
[[nodiscard]] SecretBytes secret_of_round(std::size_t round, std::size_t half) noexcept {
    return ::fixy::build_fixed_array<std::byte, kSecretBytes>([round, half](auto run) noexcept {
        std::size_t at = 0;
        for (std::byte& byte : run) {
            bool const is_copied = round % 2 == 0 && at >= half && at < 2 * half;
            std::uint64_t const position = is_copied ? at - half : at;
            std::uint64_t const word = ::foundation::reflect::fmix64((std::uint64_t{round} << 32) + position + 1);
            bool const is_flipped = is_copied && round % 4 == 2 && position == (round / 4) * (half / 6 + 1) % half;
            byte = static_cast<std::byte>(static_cast<std::uint8_t>((word ^ (is_flipped ? 16U : 0U)) & 0xFFU));
            ++at;
        }
    });
}

[[nodiscard]] ::fixy::View<std::byte const> bytes_at(TraceState const& state CRUCIBLE_LIFETIMEBOUND, std::size_t offset,
                                                     std::size_t count) noexcept {
    ::fixy::View<std::byte const> const whole = state.secret.view();
    return whole.window(offset, count).expect("the bytes of a form are inside the secret");
}
void bytes_at(TraceState const&&, std::size_t, std::size_t) = delete("the View borrows the state");

template <std::size_t N>
[[nodiscard]] ::fixy::View<std::byte const, N> static_bytes_at(TraceState const& state CRUCIBLE_LIFETIMEBOUND,
                                                               std::size_t offset) noexcept {
    ::fixy::View<std::byte const> const whole = state.secret.view();
    return whole.template window<N>(offset).expect("the bytes of a form are inside the secret");
}
template <std::size_t N>
void static_bytes_at(TraceState const&&, std::size_t) = delete("the View borrows the state");

template <class T>
[[nodiscard]] T value_at(TraceState const& state, std::size_t offset) noexcept {
    ::fixy::FixedArray<std::byte, sizeof(T)> image{};
    image.copy_window(0, bytes_at(state, offset, sizeof(T))).expect("the image holds the bytes of the value");
    if constexpr (std::is_integral_v<T>) {
        return ::fixy::read_word<::fixy::ByteOrder::little>(image.view());
    } else {
        return ::fixy::bit_cast<T>(image);
    }
}

// Each form names itself, the half of its secret and its body.

template <std::size_t Count>
struct DynamicCompare {
    static constexpr ::fixy::TextView name{"ct::eq of a run-time count"};
    static constexpr std::size_t half = Count;
    [[gnu::noinline]] static void call(TraceState& state) noexcept {
        state.result = ct::eq(bytes_at(state, 0, Count), bytes_at(state, Count, Count)) ? 1U : 0U;
    }
};

template <std::size_t Count>
struct StaticCompare {
    static constexpr ::fixy::TextView name{"ct::eq of a static extent"};
    static constexpr std::size_t half = Count;
    [[gnu::noinline]] static void call(TraceState& state) noexcept {
        state.result = ct::eq(static_bytes_at<Count>(state, 0), static_bytes_at<Count>(state, Count)) ? 1U : 0U;
    }
};

template <class T>
struct Scalars {
    static constexpr ::fixy::TextView name{"the scalar forms of ct"};
    static constexpr std::size_t half = sizeof(T);
    [[gnu::noinline]] static void call(TraceState& state) noexcept {
        T const first = value_at<T>(state, 0);
        T const second = value_at<T>(state, sizeof(T));
        T const bit = static_cast<T>(value_at<T>(state, 2 * sizeof(T)) & T{1});
        T left = ct::select(bit, first, second);
        T right = ct::mask_from_bit(bit);
        ct::cswap(ct::less(first, second), left, right);
        state.result = std::uint64_t{left} + 3 * std::uint64_t{right} + ct::is_zero(static_cast<T>(first ^ second));
    }
};

struct[[= ::fixy::session::constant_time_value{}]] TraceTag {
    ::fixy::FixedArray<std::uint8_t, 16> bytes{};
};

struct SessionCompare {
    static constexpr ::fixy::TextView name{"session::eq of two payloads"};
    static constexpr std::size_t half = sizeof(TraceTag);
    [[gnu::noinline]] static void call(TraceState& state) noexcept {
        ::fixy::session::CTPayload<TraceTag> const left{[&state]() noexcept { return value_at<TraceTag>(state, 0); }};
        ::fixy::session::CTPayload<TraceTag> const right{
            [&state]() noexcept { return value_at<TraceTag>(state, sizeof(TraceTag)); }};
        state.result = ::fixy::session::eq(left, right) ? 1U : 0U;
    }
};

[[nodiscard]] ::fixy::Secret<core::SipKeyBytes> key_of(TraceState const& state) noexcept {
    return ::fixy::mint_secret_from_call([&state]() noexcept { return value_at<core::SipKeyBytes>(state, 0); });
}

struct SignTag {
    static constexpr ::fixy::TextView name{"siphash::sign"};
    static constexpr std::size_t half = 8;
    [[gnu::noinline]] static void call(TraceState& state) noexcept {
        auto [key, tag] = ::fixy::siphash::sign(key_of(state), bytes_at(state, 512, kMessageBytes));
        state.result = ::fixy::read_word<::fixy::ByteOrder::little>(tag.view());
    }
};

// The tag of an even round is the right one.
struct VerifyTag {
    static constexpr ::fixy::TextView name{"siphash::verify"};
    static constexpr std::size_t half = 8;
    static constexpr std::size_t tag_offset = 600;
    static void prepare(TraceState& state, std::size_t round) noexcept {
        if (round % 2 != 0) return;
        core::SipTag const right =
            core::sip_hash(value_at<core::SipKeyBytes>(state, 0), bytes_at(state, 512, kMessageBytes));
        state.secret.copy_window(tag_offset, right.view()).expect("the tag is inside the secret");
    }
    [[gnu::noinline]] static void call(TraceState& state) noexcept {
        auto [key, matches] = ::fixy::siphash::verify(key_of(state), bytes_at(state, 512, kMessageBytes),
                                                      value_at<core::SipTag>(state, tag_offset));
        state.result = matches ? 1U : 0U;
    }
};

template <std::size_t Count>
struct ClearBytes {
    static constexpr ::fixy::TextView name{"zeroize_bytes"};
    static constexpr std::size_t half = Count / 2;
    [[gnu::noinline]] static void call(TraceState& state) noexcept {
        auto copy = value_at<::fixy::FixedArray<std::byte, Count>>(state, 0);
        core::zeroize_bytes(copy);
        state.result = static_cast<std::uint8_t>(copy.at(::fixy::index<0>()));
    }
};

// The control: a compare that returns at the first difference.
struct EarlyExitCompare {
    static constexpr ::fixy::TextView name{"the control"};
    static constexpr std::size_t half = 32;
    [[gnu::noinline]] static void call(TraceState& state) noexcept {
        state.result = 1;
        auto right = bytes_at(state, half, half).begin();
        for (std::byte const left : bytes_at(state, 0, half)) {
            if (left != *right) {
                state.result = 0;
                return;
            }
            ++right;
        }
    }
};

// The answer of one form: the length of its trace, the count of the secrets
// with another trace, and the count of the secrets with another result than
// the first one.
struct TraceAnswer {
    std::size_t length = 0;
    std::size_t other_traces = 0;
    std::size_t other_results = 0;
};

template <class Form>
[[nodiscard]] TraceAnswer trace_form() noexcept {
    static ct_call::IsolatedStack stack{};
    static ct_call::CallFrame frame{};
    static TraceState state{};
    Trace& trace = trace_of_form();
    TraceAnswer answer{};
    std::uint64_t first_result = 0;
    for (std::size_t round = 0; round < kSecrets; ++round) {
        state.secret = secret_of_round(round, Form::half);
        if constexpr (requires { Form::prepare(state, round); }) Form::prepare(state, round);
        state.result = 0;
        trace.steps = 0;
        trace.is_first = round == 0;
        trace.is_same = true;
        frame = ct_call::frame_of<&Form::call>(state);
        ct_call::step_isolated(frame, stack);
        if (round == 0) {
            trace.length = trace.steps;
            first_result = state.result;
        }
        answer.other_traces += trace.is_same && trace.steps == trace.length ? 0U : 1U;
        answer.other_results += state.result == first_result ? 0U : 1U;
    }
    answer.length = trace.length;
    ::fixy::report(::fixy::Sink::Out, "{}: {} steps, {} of {} secrets give another trace\n", Form::name, answer.length,
                   answer.other_traces, kSecrets);
    return answer;
}

template <class Form>
TraceAnswer check_form(Tally& tally) noexcept {
    using enum ::fixy::check::CheckOutcome;
    TraceAnswer const answer = trace_form<Form>();
    tally.count(answer.length > 4 && answer.length < kLongestTrace ? held : failed, "the trace holds the form");
    tally.count(answer.other_traces == 0 ? held : failed, "each secret gives the same instructions");
    return answer;
}

// The same check, for a form whose result must differ between two secrets.
template <class Form>
void check_deciding_form(Tally& tally) noexcept {
    using enum ::fixy::check::CheckOutcome;
    tally.count(check_form<Form>(tally).other_results != 0 ? held : failed, "the secrets give two results");
}

void check_forms(Tally& tally) noexcept {
    using enum ::fixy::check::CheckOutcome;
    tally.count(trace_form<EarlyExitCompare>().other_traces != 0 ? held : failed,
                "the test sees the branch of a compare that returns early");
    check_deciding_form<DynamicCompare<1>>(tally);
    check_deciding_form<DynamicCompare<16>>(tally);
    check_deciding_form<DynamicCompare<33>>(tally);
    check_deciding_form<DynamicCompare<100>>(tally);
    check_deciding_form<DynamicCompare<257>>(tally);
    check_deciding_form<StaticCompare<7>>(tally);
    check_deciding_form<StaticCompare<16>>(tally);
    check_deciding_form<StaticCompare<32>>(tally);
    check_deciding_form<StaticCompare<61>>(tally);
    check_deciding_form<Scalars<std::uint8_t>>(tally);
    check_deciding_form<Scalars<std::uint16_t>>(tally);
    check_deciding_form<Scalars<std::uint32_t>>(tally);
    check_deciding_form<Scalars<std::uint64_t>>(tally);
    check_deciding_form<SessionCompare>(tally);
    check_deciding_form<SignTag>(tally);
    check_deciding_form<VerifyTag>(tally);
    static_cast<void>(check_form<ClearBytes<8>>(tally));
    static_cast<void>(check_form<ClearBytes<100>>(tally));
    static_cast<void>(check_form<ClearBytes<1000>>(tally));
}

}  // namespace

int main() {
    os::SignalKey const key = ::fixy::signal::mint_test_signal_key(kTest);
    os::KernelSignalAction const previous =
        os::exchange_signal_action(key, os::SignalNumber::breakpoint_trap,
                                   os::signal_action_of(&note_step, 0, os::SignalMask::empty()))
            .expect("the kernel takes the action of a step");
    ::fixy::check::run_counted_checks(kTest, "ct_trace", [](Tally& tally) noexcept { check_forms(tally); });
    static_cast<void>(os::exchange_signal_action(key, os::SignalNumber::breakpoint_trap, previous)
                          .expect("the kernel takes the action before the test"));
    ::fixy::check::pass(kTest, "test_ct_trace_fixy: all PASSED\n");
    return 0;
}
