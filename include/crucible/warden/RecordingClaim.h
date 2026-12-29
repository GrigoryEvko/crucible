#pragma once

// One claim of the producer role of a Vigil: the thread that took it, and its number.
//
// The deadline watchdog counts the preemptions of the thread that records.  A thread can
// give the claim up and take it again later, and a different thread can record between
// the two.  That time is no time of the first recorder, so no window of the watchdog may
// go on over it.  The id of the thread cannot tell the two claims apart, and the number
// can.  A release keeps the number and takes the thread away.  So an observation after it
// finds no recorder, and it does not count what the thread does outside its claim.
//
// The number
//   It counts the claims of one Vigil in 32 bits, beside the 32 bits of the id, so one
//   atomic word holds the two.  After 4,294,967,296 claims it starts again.  Two claims
//   of one thread are equal then only when a whole multiple of that many claims lies
//   between them.  A window goes on over them only when no observation read a claim
//   between the two, for more than an hour at one claim for each microsecond.

#include <fixy/Core.h>

#include <cstdint>
#include <utility>

namespace crucible::warden {

// The id that the kernel gives the thread of a claim (gettid).  No thread has the id 0,
// which stands for no thread.
enum class RecordingThread : std::uint32_t {
};
inline constexpr RecordingThread kNoRecordingThread{0};

// The number of a claim among the claims of one Vigil.
enum class ClaimNumber : std::uint32_t {
};

// A default claim is no claim: before the first one, and for a Vigil that no watchdog
// follows.  A released claim is no claim either, and it keeps its number.
class RecordingClaim {
public:
    constexpr RecordingClaim() noexcept = default;
    constexpr RecordingClaim(ClaimNumber number, RecordingThread thread) noexcept
        : word_{(std::uint64_t{std::to_underlying(number)} << kThreadBits) | std::to_underlying(thread)} {}

    // The claim that thread takes after this one, or no claim for no thread.
    [[nodiscard]] constexpr RecordingClaim next(RecordingThread thread) const noexcept {
        if (thread == kNoRecordingThread) return RecordingClaim{};
        return RecordingClaim{ClaimNumber{::fixy::wrapping_add(std::to_underlying(number()), std::uint32_t{1})},
                              thread};
    }

    // This claim after its release: no thread, and the number from which the next claim
    // counts on.
    [[nodiscard]] constexpr RecordingClaim released() const noexcept {
        return RecordingClaim{number(), kNoRecordingThread};
    }

    [[nodiscard]] constexpr bool is_none() const noexcept { return thread() == kNoRecordingThread; }
    [[nodiscard]] constexpr RecordingThread thread() const noexcept {
        return RecordingThread{::fixy::wrapping_narrow<std::uint32_t>(word_)};
    }
    [[nodiscard]] constexpr ClaimNumber number() const noexcept {
        return ClaimNumber{::fixy::wrapping_narrow<std::uint32_t>(word_ >> kThreadBits)};
    }

    [[nodiscard]] friend constexpr bool operator==(RecordingClaim, RecordingClaim) noexcept = default;

private:
    static constexpr std::uint32_t kThreadBits = 32;

    std::uint64_t word_ = 0;
};

}  // namespace crucible::warden
