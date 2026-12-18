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

}  // namespace foundation::os::detail::wake_word_self_test
