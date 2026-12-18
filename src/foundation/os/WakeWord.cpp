// The door file of the wake word (foundation/os/WakeWord.h): the futex wake of
// the cold wake.  It issues the raw primitive of foundation/os/Syscall.h, and
// foundation/os/FutexWords.h gives the words of the call, so this file includes
// no system header.

#include <foundation/os/WakeWord.h>

#include <foundation/NoObject.h>
#include <foundation/os/FutexWords.h>
#include <foundation/os/Syscall.h>

#include <cstdint>

namespace foundation::os {

namespace detail {

// The source of the key of the futex call of this file (SyscallKey of
// foundation/os/Syscall.h).  A notifier in the allocator runs with no context,
// so no mint takes the key from one.  The class is defined only in this file,
// so only this file makes the key.  No object of the class exists.
class WakeWordKey final : ::foundation::NoObject<WakeWordKey> {
public:
    [[nodiscard]] static constexpr SyscallKey<Syscall::futex> make_() noexcept { return SyscallKey<Syscall::futex>{}; }
};

}  // namespace detail

void WakeWord::issue_wake_() const noexcept {
    // A wake of one waiter on a word of the process gives the count of the
    // woken waiters, and no error, so the answer is not read.
    long const answer = raw_syscall(detail::WakeWordKey::make_(), Word{static_cast<void const*>(&word_)},
                                    Word{kFutexWakePrivate}, Word{1U});
    static_cast<void>(answer);
    static_cast<void>(wakes_.fetch_add_acq_rel(1U));
}

}  // namespace foundation::os
