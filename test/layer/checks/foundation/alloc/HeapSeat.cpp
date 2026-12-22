// The compile-time checks of foundation/alloc/HeapSeat.h.

#include <foundation/alloc/HeapSeat.h>

#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/reflect/ZeroImage.h>

#include <type_traits>
#include <utility>

namespace foundation::alloc {

// A seat is one word, and the word of the watcher is a half of one.  A new seat
// is vacant and a new word of the watcher is free, and both are zero bytes.  So
// the slot of a heap that no claim used needs no write.
static_assert(sizeof(HeapSeat) == 8 && sizeof(WatcherWord) == 4);
static_assert(::foundation::reflect::ZeroImage<HeapSeat> && ::foundation::reflect::ZeroImage<WatcherWord>);

// Other threads reach both words at their address.
static_assert(!std::is_copy_constructible_v<HeapSeat> && !std::is_move_constructible_v<HeapSeat>);
static_assert(!std::is_copy_constructible_v<WatcherWord> && !std::is_move_constructible_v<WatcherWord>);

// Each proof is linear and stays on its thread.  No copy, no assignment, no
// default constructor and no bytes make one, so only the doors of the seat and
// of the word do.
template <class Proof>
concept MadeByItsDoorOnly = ::foundation::linear::is_linear_v<Proof> && !std::is_copy_constructible_v<Proof>
                         && !std::is_copy_assignable_v<Proof> && !std::is_move_assignable_v<Proof>
                         && !std::is_default_constructible_v<Proof> && !std::is_trivially_copyable_v<Proof>
                         && !std::is_constructible_v<Proof, HeapSeat&> && !::foundation::transfer::Sendable<Proof>;
static_assert(MadeByItsDoorOnly<ParkedHeap> && MadeByItsDoorOnly<OrphanedHeap> && MadeByItsDoorOnly<PurgingHeap>);
static_assert(MadeByItsDoorOnly<WatchDuty> && MadeByItsDoorOnly<SilentWatch>);

// A proof ends only at a call that gives it up.
template <class Proof>
concept WakesAs = requires(Proof&& parked) { static_cast<Proof&&>(parked).wake(); };
static_assert(WakesAs<ParkedHeap> && !WakesAs<ParkedHeap&>);

// A thread reads the word of the watcher with a proof of its fence: a parked
// heap for the duty, an orphaned heap for the request, and a silent watch for
// the second read.  A step takes the duty.  No other proof goes in.
template <class Argument>
concept AsksForTheDuty = requires(WatcherWord& word, Argument&& argument) { word.try_watch(argument); };
template <class Argument>
concept AsksForAWatcher =
    requires(WatcherWord& word, Argument&& argument) { word.ask_for_watcher(static_cast<Argument&&>(argument)); };
template <class Argument>
concept Steps = requires(HeapSeat& seat, Argument&& argument, SeatEpoch now) { seat.try_purge(argument, now); };
template <class Argument>
concept ReadsASecondTime = requires(HeapSeat const& seat, Argument&& argument) { seat.is_unsettled(argument); };
static_assert(AsksForTheDuty<ParkedHeap> && !AsksForTheDuty<OrphanedHeap> && !AsksForTheDuty<HeapSeat&>);
static_assert(AsksForAWatcher<OrphanedHeap> && !AsksForAWatcher<OrphanedHeap&> && !AsksForAWatcher<ParkedHeap>);
static_assert(Steps<WatchDuty> && !Steps<SilentWatch> && !Steps<ParkedHeap>);
static_assert(ReadsASecondTime<SilentWatch> && !ReadsASecondTime<WatchDuty> && !ReadsASecondTime<int>);

}  // namespace foundation::alloc
