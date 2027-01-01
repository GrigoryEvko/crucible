// The door file of the wake word (foundation/os/WakeWord.h): the futex wake of
// the cold wake, and the futex wait and wake of the word waits.  It issues the
// raw primitive of foundation/os/Syscall.h, and foundation/os/FutexWords.h
// gives the words of the call, so this file includes no system header.

#include <foundation/os/WakeWord.h>

#include <foundation/NoObject.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Fatal.h>
#include <foundation/os/Errno.h>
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

void wait_word_while(core::Atomic<std::uint32_t>& word, std::uint32_t value) noexcept {
    // A wait with no deadline has the address zero in the fourth word, and
    // the bitset in the sixth word matches each wake.
    long const answer =
        raw_syscall(detail::WakeWordKey::make_(), Word{static_cast<void const*>(&word)}, Word{kFutexWaitBitsetPrivate},
                    Word{value}, Word{}, Word{}, Word{kFutexBitsetMatchAny});
    // Zero is a wake, eagain is a word that held another value, and eintr is
    // a signal.  Each other answer is a defect, because the word belongs to
    // the process and the wait has no deadline.
    bool const is_end_of_wait =
        answer == 0 || answer == -static_cast<long>(Errno::eagain) || answer == -static_cast<long>(Errno::eintr);
    if (!is_end_of_wait) {
        core::fatal("foundation: the kernel refused a futex wait on a word of the process, with the answer {}", answer);
    }
}

namespace {

// The sleep of the two waits with a time.
[[nodiscard]] NapEnd wait_word_for(core::Atomic<std::uint32_t>& word, std::uint32_t value,
                                   KernelTimespec const& time) noexcept {
    long const answer = raw_syscall(detail::WakeWordKey::make_(), Word{static_cast<void const*>(&word)},
                                    Word{kFutexWaitPrivate}, Word{value}, Word{static_cast<void const*>(&time)});
    // The answers of wait_word_while, and etimedout for the end of the nap.
    if (answer == -static_cast<long>(Errno::etimedout)) return NapEnd::time_passed;
    if (answer == 0 || answer == -static_cast<long>(Errno::eagain) || answer == -static_cast<long>(Errno::eintr))
        return NapEnd::ended_early;
    core::fatal("foundation: the kernel refused a futex wait with a time on a word of the process, with the "
                "answer {}",
                answer);
}

}  // namespace

NapEnd wait_word_briefly(core::Atomic<std::uint32_t>& word, std::uint32_t value, Nap nap) noexcept {
    return wait_word_for(word, value,
                         KernelTimespec{.seconds = 0, .nanoseconds = std::int64_t{nap.microseconds()} * 1000});
}

NapEnd wait_word_at_most(core::Atomic<std::uint32_t>& word, std::uint32_t value, SleepMilliseconds time) noexcept {
    std::int64_t const milliseconds = time.raw();
    return wait_word_for(
        word, value,
        KernelTimespec{.seconds = milliseconds / 1000, .nanoseconds = milliseconds % 1000 * std::int64_t{1000000}});
}

void wake_waiters_at(WakeAddress address) noexcept {
    long const answer =
        raw_syscall(detail::WakeWordKey::make_(), Word{address.raw()}, Word{kFutexWakePrivate}, Word{0x7FFFFFFFU});
    // The answer is the count of the woken waiters, or a refusal.  A late wake can get einval:
    // its word ended, and a thread waits for a mutex with priority inheritance at the address
    // now.  Each waiter of the ended word read its change before, so nobody sleeps for ever.
    // After each other refusal a waiter could, so it is a defect.
    if (answer < 0 && answer != -static_cast<long>(Errno::einval)) [[unlikely]] {
        core::fatal("foundation: the kernel refused a futex wake on a word of the process, with the answer {}", answer);
    }
}

}  // namespace foundation::os
