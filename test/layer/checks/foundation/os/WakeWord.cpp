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

}  // namespace foundation::os::detail::wake_word_self_test
