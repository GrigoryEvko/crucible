// A step of the watcher has an idle heap alone.  A copy of its proof would put the
// heap back two times, and the second time a different thread can have it.  So the
// proof does not copy.

#include <foundation/alloc/HeapSeat.h>

#include <cstdint>
#include <utility>

void finish_two_times(::foundation::alloc::WatchDuty const& duty, ::foundation::alloc::PurgingHeap&& purging) noexcept;

void finish_two_times(::foundation::alloc::WatchDuty const& duty, ::foundation::alloc::PurgingHeap&& purging) noexcept {
    constexpr ::foundation::alloc::SeatEpoch now{std::uint32_t{2}};
    ::foundation::alloc::PurgingHeap copy = purging;
    static_cast<void>(std::move(purging).finish(duty, now, ::foundation::alloc::SeatRest::none));
    static_cast<void>(std::move(copy).finish(duty, now, ::foundation::alloc::SeatRest::none));
}

int main() { return 0; }
