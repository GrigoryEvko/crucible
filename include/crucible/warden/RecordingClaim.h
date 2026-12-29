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

// The cell in which the recording thread of a Vigil tells its claim to the watchdog.  The
// holder of the producer role writes it, and each thread reads it.
//
// The watchdog must see a release that comes while it counts, so it reads the cell and no
// value from an earlier read.  The type holds that rule: a cell does not copy, and no
// cell starts from a claim.  So a caller of the watchdog can give it only the cell that the
// recorder writes.
class RecordingClaimCell {
public:
    RecordingClaimCell() noexcept = default;
    RecordingClaimCell(RecordingClaimCell const&) =
        delete("a copy of the cell keeps an old claim, and it misses the release of the recorder");
    RecordingClaimCell& operator=(RecordingClaimCell const&) =
        delete("a copy of the cell keeps an old claim, and it misses the release of the recorder");
    RecordingClaimCell(RecordingClaimCell&&) = delete("the watchdog reads the cell at its place");
    RecordingClaimCell& operator=(RecordingClaimCell&&) = delete("the watchdog reads the cell at its place");
    ~RecordingClaimCell() noexcept = default;

    [[nodiscard]] RecordingClaim read() const noexcept { return claim_.load_acquire(); }

    // thread took the producer role.  Only the holder of the role calls this.
    void take(RecordingThread thread) noexcept { claim_.store_release(read().next(thread)); }
    // The holder of the producer role gives it up.  Only the holder calls this, before the
    // role is free.
    void release() noexcept { claim_.store_release(read().released()); }

private:
    ::fixy::Atomic<RecordingClaim> claim_{RecordingClaim{}};
};

}  // namespace crucible::warden
