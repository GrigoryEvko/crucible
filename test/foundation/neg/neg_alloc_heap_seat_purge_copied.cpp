// One step of the purge has an idle heap alone.  A copy of its proof would let two
// steps reach the heap at one time, and put it back two times.  So the proof does
// not copy.

#include <foundation/alloc/HeapSeat.h>

#include <cstdint>
#include <utility>

void finish_two_times(::foundation::alloc::PurgingHeap&& purging) noexcept;

void finish_two_times(::foundation::alloc::PurgingHeap&& purging) noexcept {
    constexpr ::foundation::alloc::SeatEpoch now{std::uint32_t{2}};
    ::foundation::alloc::PurgingHeap copy = purging;
    static_cast<void>(std::move(purging).finish(now, ::foundation::alloc::SeatRest::none));
    static_cast<void>(std::move(copy).finish(now, ::foundation::alloc::SeatRest::none));
}

int main() { return 0; }
