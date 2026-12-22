// A thread that parks its heap and drops the proof never takes the heap back.  It
// would then go on with a heap that a step of the purge can take.  So a call that
// leaves the proof does not compile.

#include <foundation/alloc/HeapSeat.h>

#include <cstdint>

void sleep_with_no_proof(::foundation::alloc::HeapSeat& seat) noexcept;

void sleep_with_no_proof(::foundation::alloc::HeapSeat& seat) noexcept {
    seat.park(::foundation::alloc::SeatEpoch{std::uint32_t{1}});
}

int main() { return 0; }
