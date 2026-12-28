// Tests of CallRef of foundation/core/CallRef.h: a call through a lambda, a
// function and a member function, the result of each form, and an argument
// of a type that cannot move.  A test of ErasedAddress pins the one form of
// static storage that the rule view-escape admits: a const erased address
// with a constant initializer that names an object of static storage.  The
// tests of ErasedCall run a frame with its function, and a call of the empty
// one ends its process.

#include <foundation/core/CallRef.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

using ::foundation::core::CallRef;

// A proof that cannot copy and cannot move, as the proof of a stage is.
struct StageProof {
    std::uint32_t round = 0;

    explicit constexpr StageProof(std::uint32_t value) noexcept : round{value} {}
    StageProof(StageProof const&) = delete("the test passes the proof by reference only");
    StageProof(StageProof&&) = delete("the test passes the proof by reference only");
    StageProof& operator=(StageProof const&) = delete("the test passes the proof by reference only");
    StageProof& operator=(StageProof&&) = delete("the test passes the proof by reference only");
};

[[nodiscard]] std::uint32_t add_seven(std::uint32_t value) noexcept { return value + 7; }

struct Counter {
    std::uint32_t total = 0;

    [[nodiscard]] std::uint32_t add(std::uint32_t value) noexcept {
        total += value;
        return total;
    }
};

// A lambda that a name holds: the CallRef calls the same object, so its
// state changes.
void test_call_through_a_lambda() {
    std::uint32_t calls = 0;
    auto count = [&calls](std::uint32_t value) noexcept {
        calls += value;
        return calls;
    };
    CallRef<std::uint32_t(std::uint32_t) noexcept> const call_ref{count};
    CRUCIBLE_FATAL_INVARIANT(call_ref(2) == 2);
    CRUCIBLE_FATAL_INVARIANT(call_ref(3) == 5);
    CRUCIBLE_FATAL_INVARIANT(calls == 5);
}

// A function has no object.
void test_call_through_a_function() {
    CallRef<std::uint32_t(std::uint32_t) noexcept> const call_ref =
        CallRef<std::uint32_t(std::uint32_t) noexcept>::of<&add_seven>();
    CRUCIBLE_FATAL_INVARIANT(call_ref(1) == 8);
}

// A member function runs on the object that bind took.
void test_call_through_a_member() {
    Counter counter{};
    CallRef<std::uint32_t(std::uint32_t) noexcept> const call_ref =
        CallRef<std::uint32_t(std::uint32_t) noexcept>::bind<&Counter::add>(counter);
    CRUCIBLE_FATAL_INVARIANT(call_ref(4) == 4);
    CRUCIBLE_FATAL_INVARIANT(call_ref(6) == 10);
    CRUCIBLE_FATAL_INVARIANT(counter.total == 10);
}

// A signature with a void result drops the result of the callable, and an
// argument that cannot move reaches the callable by reference.
void test_void_result_and_proof_argument() {
    std::uint32_t seen = 0;
    auto read_round = [&seen](StageProof const& proof) noexcept {
        seen = proof.round;
        return proof.round + 1;
    };
    CallRef<void(StageProof const&) noexcept> const call_ref{read_round};
    call_ref(StageProof{9});
    CRUCIBLE_FATAL_INVARIANT(seen == 9);
}

// A CallRef is two words: the address of the callable and the thunk.
void test_two_words() { CRUCIBLE_FATAL_INVARIANT(sizeof(CallRef<void() noexcept>) == 2 * sizeof(void*)); }

// The walk of the scope brand reads each class one time.  So it ends on a
// closure over a local class that holds an optional reference of its own
// type, and the CallRef takes the closure.
void test_walk_ends_on_a_cycle() {
    struct NodeBrand final {};
    struct Node {
        ::foundation::core::Option<::foundation::core::Ref<Node, NodeBrand>> next{};
        std::uint32_t value = 0;
    };
    Node node{.next = {}, .value = 4};
    auto read_value = [&node]() noexcept { return node.value; };
    static_assert(::foundation::core::HoldsNoScopeBrand<decltype(read_value)>);
    CallRef<std::uint32_t() noexcept> const call_ref{read_value};
    CRUCIBLE_FATAL_INVARIANT(call_ref() == 4);
}

// The walk has no depth limit.  A chain of nine closures with no scope brand
// holds no brand at any step, so the CallRef takes its last closure.
void test_walk_of_a_deep_chain() {
    std::uint32_t value = 6;
    auto first = [&value]() noexcept { return value; };
    auto second = [&first]() noexcept { return first(); };
    auto third = [&second]() noexcept { return second(); };
    auto fourth = [&third]() noexcept { return third(); };
    auto fifth = [&fourth]() noexcept { return fourth(); };
    auto sixth = [&fifth]() noexcept { return fifth(); };
    auto seventh = [&sixth]() noexcept { return sixth(); };
    auto eighth = [&seventh]() noexcept { return seventh(); };
    auto ninth = [&eighth]() noexcept { return eighth(); };
    static_assert(::foundation::core::HoldsNoScopeBrand<decltype(ninth)>);
    CallRef<std::uint32_t() noexcept> const call_ref{ninth};
    CRUCIBLE_FATAL_INVARIANT(call_ref() == 6);
}

// An object of static storage, and a const erased address of it with a
// constant initializer.  The object lives as long as the address, so the rule
// view-escape admits the static address.
int static_count = 11;
constexpr ::foundation::core::ErasedAddress static_count_address =
    ::foundation::core::mint_erased_address(static_count);

// The const static address gives the static object back.
void test_static_address_of_static_object() {
    CRUCIBLE_FATAL_INVARIANT(::foundation::core::detail::restore_erased_<int>(static_count_address) == 11);
    ::foundation::core::detail::restore_erased_<int>(static_count_address) = 12;
    CRUCIBLE_FATAL_INVARIANT(static_count == 12);
}

// A frame with the two functions that an erased call can take.  The second one ends
// the call that runs it, as the thread of an owned frame does.
struct CountingFrame {
    std::uint32_t count = 0;
    ::foundation::core::Option<::foundation::core::ErasedCall> held{};

    static void add_one(CountingFrame& frame) noexcept { ++frame.count; }
    static void end_the_call(CountingFrame& frame) noexcept {
        frame.held = ::foundation::core::none;
        ++frame.count;
    }
};
struct CountingBase {
    std::uint32_t count = 0;
};
struct DerivedFrame : CountingBase {};
void add_to_base(CountingBase& frame) noexcept { ++frame.count; }
void read_base(CountingBase const& /*frame*/) noexcept {}
void can_throw(CountingBase& /*frame*/) {}

using ::foundation::core::ErasedCall;
using ::foundation::core::FrameFunction;
static_assert(FrameFunction<&add_to_base, CountingBase> && FrameFunction<&read_base, CountingBase>);
static_assert(!FrameFunction<&add_to_base, DerivedFrame> && !FrameFunction<&can_throw, CountingBase>);
static_assert(sizeof(ErasedCall) == 2 * sizeof(void*) && !std::is_trivially_copyable_v<ErasedCall>);

// A call runs its function on its frame each time, a call assigned over an empty one
// runs too, and the function can end the call that runs it.
void test_erased_call_of_a_frame() {
    CountingFrame frame{};
    ErasedCall call{};
    CRUCIBLE_FATAL_INVARIANT(!call.holds_call());
    call = ErasedCall::of<&CountingFrame::add_one>(frame);
    CRUCIBLE_FATAL_INVARIANT(call.holds_call());
    call();
    call();
    CRUCIBLE_FATAL_INVARIANT(frame.count == 2);
    frame.held = ::foundation::core::some(ErasedCall::of<&CountingFrame::end_the_call>(frame));
    for (ErasedCall const& held : frame.held)
        held();
    CRUCIBLE_FATAL_INVARIANT(frame.count == 3 && frame.held.is_none());
}

// A call of the empty call ends the process with its reason, and it does not jump to a
// null address.
void test_empty_erased_call_ends_the_process() {
    constexpr ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            ErasedCall const call{};
            call();
        },
        "a call of an ErasedCall that holds no function");
}

}  // namespace

int main() {
    test_call_through_a_lambda();
    test_call_through_a_function();
    test_call_through_a_member();
    test_void_result_and_proof_argument();
    test_two_words();
    test_walk_ends_on_a_cycle();
    test_walk_of_a_deep_chain();
    test_static_address_of_static_object();
    test_erased_call_of_a_frame();
    test_empty_erased_call_ends_the_process();
    return 0;
}
