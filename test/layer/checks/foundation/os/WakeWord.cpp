// The compile-time checks of foundation/os/WakeWord.h.

#include <foundation/os/WakeWord.h>

#include <foundation/Transfer.h>
#include <foundation/reflect/ZeroImage.h>

#include <type_traits>

namespace foundation::os::detail::wake_word_self_test {

// A consumer waits on the address of the word, so it neither copies nor moves.
static_assert(!std::is_copy_constructible_v<WakeWord> && !std::is_move_constructible_v<WakeWord>);
static_assert(!std::is_copy_assignable_v<WakeWord> && !std::is_move_assignable_v<WakeWord>);

// Each notifier and the consumer write the word at the same time.
static_assert(::foundation::transfer::Synchronized<WakeWord>);

// A word of zero bytes holds running and no wake, so a word in memory that a
// child of fork() reads as zeros holds no parked mark.
static_assert(::foundation::reflect::ZeroImage<WakeWord>);

// A nap takes 1 to 16,000 microseconds.
static_assert(Nap::of_microseconds(0).microseconds() == 1 && Nap::of_microseconds(50).microseconds() == 50);
static_assert(Nap::of_microseconds(~0U) == Nap::longest() && Nap::longest().microseconds() == 16000);

// Two threads write a word of a napper at the same time, and it stays at its address.
static_assert(::foundation::transfer::Synchronized<NapWord> && ::foundation::reflect::ZeroImage<NapWord>);
static_assert(!std::is_copy_constructible_v<NapWord> && !std::is_move_constructible_v<NapWord>);

// The guess of the consumer lies on a cache line that no notifier reads.
static_assert(alignof(NapWord) == 64 && sizeof(NapWord) == 128);

// The guess after a row of waits whose causes came in the same way.
[[nodiscard]] consteval WaitGuess after_a_row(WaitGuess guess, CauseCame came, int waits) {
    for (int wait = 0; wait < waits; ++wait)
        guess = guess.after(came);
    return guess;
}
inline constexpr WaitGuess kAllLate = after_a_row(WaitGuess{}, CauseCame::after_the_spin, 100);

// A new consumer spins.  Ten late causes in a row do not end its spins, and eleven do.  After a
// long row of late causes, two early ones start no spin, and three do.
static_assert(WaitGuess{}.should_spin() && !kAllLate.should_spin());
static_assert(after_a_row(WaitGuess{}, CauseCame::after_the_spin, 10).should_spin());
static_assert(!after_a_row(WaitGuess{}, CauseCame::after_the_spin, 11).should_spin());
static_assert(!after_a_row(kAllLate, CauseCame::inside_the_spin, 2).should_spin());
static_assert(after_a_row(kAllLate, CauseCame::inside_the_spin, 3).should_spin());

// Equal causes in a row reach a guess that no more of them changes, so the word gets no store.
static_assert(WaitGuess{}.after(CauseCame::inside_the_spin) == WaitGuess{});
static_assert(kAllLate.after(CauseCame::after_the_spin) == kAllLate);
static_assert(after_a_row(kAllLate, CauseCame::inside_the_spin, 100) == WaitGuess{});

// One early cause of each two keeps the spins, and one of each eight does not start them.
[[nodiscard]] consteval bool spins_after_a_mix(WaitGuess guess, int late_beside_an_early_one) {
    for (int turn = 0; turn < 50; ++turn) {
        guess = after_a_row(guess, CauseCame::after_the_spin, late_beside_an_early_one);
        if (!guess.should_spin()) return false;
        guess = guess.after(CauseCame::inside_the_spin);
    }
    return true;
}
static_assert(spins_after_a_mix(WaitGuess{}, 1) && !spins_after_a_mix(WaitGuess{}, 7));

}  // namespace foundation::os::detail::wake_word_self_test
