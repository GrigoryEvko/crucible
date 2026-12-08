// The body of a lap starts the next lap of the same slot.  That lap would end
// the object that the Ref of the body names, so the door refuses a body that
// reaches the holder.

#include <foundation/core/Index.h>
#include <foundation/core/LapSealed.h>

int main() {
    ::foundation::core::LapSealed<int, 2> laps{};
    auto const slot = ::foundation::core::Index<2>::check(0).expect("0 is below 2");
    return laps.with_next_lap(
        slot, []() noexcept { return 7; },
        [&laps, slot](::foundation::core::LapRef<int> lap) noexcept {
            int const before = **lap;
            laps.with_next_lap(slot, []() noexcept { return 8; }, [](::foundation::core::LapRef<int>) noexcept {});
            return before;
        });
}
