// A thread wakes one time for each sleep.  A wake of a proof that the thread
// keeps would let it wake a second time and take a heap that a step has.  So
// wake() takes only a proof that the caller gives up.

#include <foundation/alloc/HeapSeat.h>

#include <utility>

void wake_two_times(::foundation::alloc::ParkedHeap&& parked) noexcept;

void wake_two_times(::foundation::alloc::ParkedHeap&& parked) noexcept {
    static_cast<void>(parked.wake());
    static_cast<void>(std::move(parked).wake());
}

int main() { return 0; }
