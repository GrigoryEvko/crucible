// The compile-time checks of foundation/os/SleeperWord.h.

#include <foundation/os/SleeperWord.h>

#include <foundation/Transfer.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/reflect/ZeroImage.h>

#include <cstdint>
#include <type_traits>

namespace foundation::os::detail::sleeper_word_checks {

enum class Answered : std::uint32_t {
    closed[[= waited_on{}]] = 0,
    half_open[[= waited_on{}]] = 5,
    open[[= ends_waits{}]] = 31,
};
enum class MissesOne : std::uint32_t {
    closed[[= waited_on{}]],
    open,
};
enum class GivesBoth : std::uint32_t {
    closed[[= waited_on{}]][[= ends_waits{}]],
    open[[= ends_waits{}]],
};
enum class PastTheNumbers : std::uint32_t {
    closed[[= waited_on{}]] = 0,
    open[[= ends_waits{}]] = 32,
};
enum class OfAByte : std::uint8_t {
    closed[[= waited_on{}]],
    open[[= ends_waits{}]],
};
enum class TwoNames : std::uint32_t {
    closed[[= waited_on{}]] = 0,
    shut[[= ends_waits{}]] = 0,
    open[[= ends_waits{}]] = 1,
};

// Each enumerator gives one answer, and it alone has its number, which is below 32 (the
// states).
static_assert(SleeperState<Answered>);
static_assert(!SleeperState<MissesOne> && !SleeperState<GivesBoth> && !SleeperState<PastTheNumbers>);
static_assert(!SleeperState<OfAByte> && !SleeperState<std::uint32_t> && !SleeperState<TwoNames>);
static_assert(is_waited_on(Answered::closed) && is_waited_on(Answered::half_open) && !is_waited_on(Answered::open));

// A number that no enumerator names is no state, below 32 and above it.
static_assert(KnownState<Answered::open> && !KnownState<static_cast<Answered>(7)>);
static_assert(!KnownState<static_cast<Answered>(40)> && !EndsWaits<static_cast<Answered>(40)>);
static_assert(!EndsWaits<static_cast<Answered>(7)> && !IsWaitedOn<static_cast<Answered>(7)>);

// A count is waited on above zero, and a different number state is no count.
struct Count final {
    std::uint32_t raw = 0;
    [[nodiscard]] constexpr bool is_waited_on() const noexcept { return raw != 0; }
};
struct Phase final {
    std::uint32_t raw = 0;
    [[nodiscard]] constexpr bool is_waited_on() const noexcept { return raw == 2; }
};
struct NoAnswer final {
    std::uint32_t raw = 0;
};
static_assert(CountState<Count> && NumberState<Phase> && !CountState<Phase> && !SleeperState<NoAnswer>);

// The word keeps the number alone, so a state with a second member with data fits no word, and
// neither does a state whose answer reads an object that can change.
struct WithSecondMember final {
    std::uint32_t raw = 0;
    bool is_urgent = false;
    [[nodiscard]] constexpr bool is_waited_on() const noexcept { return raw != 0 || is_urgent; }
};
inline constinit std::uint32_t limit_of_waits = 0;
struct WithMovingAnswer final {
    std::uint32_t raw = 0;
    [[nodiscard]] bool is_waited_on() const noexcept { return raw > limit_of_waits; }
};
static_assert(!SleeperState<WithSecondMember> && !SleeperState<WithMovingAnswer>);

// A state that ends the waits at three is no count.
struct EndsAtThree final {
    std::uint32_t raw = 0;
    [[nodiscard]] constexpr bool is_waited_on() const noexcept { return raw == 1 || raw == 2; }
};
static_assert(NumberState<EndsAtThree> && !CountState<EndsAtThree>);

// A changer stores only a state that ends the waits, and a waiter marks only a state that a
// thread waits on.  A step down belongs to a count.
template <class State, State kNext>
concept CanChangeTo = requires(SleeperWord<State>& word) { word.template change_to<kNext>(); };
template <class State, State kNext>
concept CanChangeWithNoWake =
    requires(SleeperWord<State>& word) { static_cast<void>(word.template change_with_no_wake<kNext>()); };
template <class State, State kGuess>
concept CanMarkFrom = requires(SleeperWord<State>& word) { static_cast<void>(word.template try_mark_from<kGuess>()); };
template <class State>
concept CanStepDown = requires(SleeperWord<State>& word) { static_cast<void>(word.step_down()); };
static_assert(CanChangeTo<Answered, Answered::open> && !CanChangeTo<Answered, Answered::half_open>);
static_assert(CanChangeWithNoWake<Answered, Answered::open> && !CanChangeWithNoWake<Answered, Answered::closed>);
static_assert(CanMarkFrom<Answered, Answered::closed> && !CanMarkFrom<Answered, Answered::open>);
static_assert(CanChangeTo<Count, Count{0}> && !CanChangeTo<Count, Count{1}>);
static_assert(CanStepDown<Count> && !CanStepDown<Phase> && !CanStepDown<Answered>);

// A swap starts from a state where nobody sleeps, because it wakes nobody.  The zero of a count
// can keep the bit of a sleeper, so a count has no swap.
template <class State, State kSeen>
concept CanSwapFrom = requires(SleeperWord<State>& word) { static_cast<void>(word.template swap_from<kSeen>(kSeen)); };
static_assert(CanSwapFrom<Answered, Answered::open> && !CanSwapFrom<Answered, Answered::closed>);
static_assert(!CanSwapFrom<Answered, static_cast<Answered>(7)> && !CanSwapFrom<Count, Count{0}>);

// The zero of a count can keep the bit of a sleeper, so no waiter of a count asks for it with
// the compare of the whole word.
template <class State, State kEnd>
concept CanAskHolds = requires(SleeperWord<State> const& word) { static_cast<void>(word.template holds<kEnd>()); };
static_assert(CanAskHolds<Answered, Answered::open> && !CanAskHolds<Answered, Answered::closed>);
static_assert(CanAskHolds<Phase, Phase{1}> && !CanAskHolds<Count, Count{0}>);

// A sleep takes the proof of a flush or the reason why there is none (the sleep).
template <class Answer>
concept CanSleep = requires(SleeperWord<Answered>& word, Answer (*answer)()) { word.sleep_one_time(answer()); };
static_assert(CanSleep<::foundation::alloc::OutboxFlushed> && CanSleep<KeepsOutbox>);
static_assert(!CanSleep<bool> && !CanSleep<int>);

// A thread sleeps on the address of the word, so it neither copies nor moves.  Two threads
// change it at the same time.
static_assert(!std::is_copy_constructible_v<SleeperWord<Answered>>
              && !std::is_move_constructible_v<SleeperWord<Answered>>);
static_assert(!std::is_copy_assignable_v<SleeperWord<Answered>> && !std::is_move_assignable_v<SleeperWord<Answered>>);
static_assert(::foundation::transfer::Synchronized<SleeperWord<Answered>>);
static_assert(sizeof(SleeperWord<Answered>) == 4 && sizeof(SleeperWord<Count>) == 4);

// A word of a number state starts in the state of its zero bytes, and a word of an enum names
// its first state.
static_assert(::foundation::reflect::ZeroImage<SleeperWord<Count>>);
static_assert(std::is_default_constructible_v<SleeperWord<Count>>
              && !std::is_default_constructible_v<SleeperWord<Answered>>);

}  // namespace foundation::os::detail::sleeper_word_checks
