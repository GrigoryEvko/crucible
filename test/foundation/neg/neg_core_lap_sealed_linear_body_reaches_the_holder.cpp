// The body of a lap captures a linear end by move, and it starts the next lap
// of the same slot through a reference to the holder.  The reach of the holder
// comes first, so the door refuses the body with that reason, also for a body
// that holds a linear value.

#include <foundation/Linear.h>
#include <foundation/core/Index.h>
#include <foundation/core/LapSealed.h>

#include <utility>

namespace {
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] End {
    int handle = 0;
    constexpr explicit End(int value) noexcept : handle{value} {}
    constexpr End(End&&) noexcept = default;
    constexpr End& operator=(End&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    End(End const&) = delete("a linear end of the fixture does not copy");
    End& operator=(End const&) = delete("a linear end of the fixture does not copy");
};
}  // namespace

int main() {
    ::foundation::core::LapSealed<int, 2> laps{};
    auto const slot = ::foundation::core::Index<2>::check(0).expect("0 is below 2");
    End end{2};
    laps.with_next_lap(
        slot, []() noexcept { return 7; },
        [&laps, slot, held = std::move(end)](::foundation::core::LapRef<int> lap) noexcept {
            int const before = **lap;
            laps.with_next_lap(slot, []() noexcept { return 8; }, [](::foundation::core::LapRef<int>) noexcept {});
            return before + held.handle;
        });
    return 0;
}
