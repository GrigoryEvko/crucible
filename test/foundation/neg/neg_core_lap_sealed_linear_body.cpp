// The body of a lap captures a linear end by move.  The door calls the body
// with no consume, so the end would end with the body.  The linear twin of the
// door refuses the body, and gives its reason (LinearBody of
// foundation/core/DoorGates.h).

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
    End end{2};
    laps.with_next_lap(
        ::foundation::core::Index<2>::check(0).expect("0 is below 2"), []() noexcept { return 7; },
        [held = std::move(end)](::foundation::core::LapRef<int> lap) noexcept { return **lap + held.handle; });
    return 0;
}
