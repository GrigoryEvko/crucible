// The compile-time checks of crucible/warden/RecordingClaim.h.

#include <crucible/warden/RecordingClaim.h>

#include <type_traits>

namespace crucible::warden {

inline constexpr RecordingThread kFirst{7};
inline constexpr RecordingThread kSecond{0xFFFFFFFFU};

// One word holds a claim, so one atomic store publishes it.
static_assert(sizeof(RecordingClaim) == 8 && std::is_trivially_copyable_v<RecordingClaim>);

// No claim is the default, and no thread takes one.
static_assert(RecordingClaim{}.is_none() && RecordingClaim{} == RecordingClaim{}.next(kNoRecordingThread));

// A claim gives its two parts back, also with each bit set.
static_assert(RecordingClaim{}.next(kFirst) == RecordingClaim{ClaimNumber{1}, kFirst});
static_assert(RecordingClaim(ClaimNumber{0xFFFFFFFFU}, kSecond).thread() == kSecond
              && RecordingClaim(ClaimNumber{0xFFFFFFFFU}, kSecond).number() == ClaimNumber{0xFFFFFFFFU});

// Two claims of one thread are two, with a claim of a different thread between them and
// with none.
static_assert(RecordingClaim{}.next(kFirst) != RecordingClaim{}.next(kFirst).next(kFirst));
static_assert(RecordingClaim{}.next(kFirst) != RecordingClaim{}.next(kFirst).next(kSecond).next(kFirst));

// A released claim is no claim, and the next claim of the same thread is not the one before
// the release.
static_assert(RecordingClaim{}.next(kFirst).released().is_none());
static_assert(RecordingClaim{}.next(kFirst).released().next(kFirst) == RecordingClaim(ClaimNumber{2}, kFirst));

// Only the recorder fills a cell: no cell starts from a claim, and none copies or moves.  So
// no caller of the watchdog can give it a claim that somebody read before.
static_assert(!std::is_constructible_v<RecordingClaimCell, RecordingClaim>);
static_assert(!std::is_copy_constructible_v<RecordingClaimCell> && !std::is_copy_assignable_v<RecordingClaimCell>);
static_assert(!std::is_move_constructible_v<RecordingClaimCell> && !std::is_move_assignable_v<RecordingClaimCell>);
static_assert(sizeof(RecordingClaimCell) == 8);

// The number starts again after its largest value, and a claim of a thread stays a claim.
static_assert(RecordingClaim(ClaimNumber{0xFFFFFFFFU}, kFirst).next(kFirst) == RecordingClaim(ClaimNumber{0}, kFirst));
static_assert(!RecordingClaim(ClaimNumber{0}, kFirst).is_none());

}  // namespace crucible::warden
