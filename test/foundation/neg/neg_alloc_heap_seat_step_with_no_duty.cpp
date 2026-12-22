// Only the thread that watches steps over the idle heaps.  With two steps at one
// time, one step passes over a heap that the other one has, and a block that gets
// free in that time stays with no watcher.  So a step takes the duty.

#include <foundation/alloc/HeapSeat.h>

#include <cstdint>

bool step_with_no_duty(::foundation::alloc::HeapSeat& seat) noexcept;

bool step_with_no_duty(::foundation::alloc::HeapSeat& seat) noexcept {
    return seat.try_purge(::foundation::alloc::SeatEpoch{std::uint32_t{2}}).is_some();
}

int main() { return 0; }
