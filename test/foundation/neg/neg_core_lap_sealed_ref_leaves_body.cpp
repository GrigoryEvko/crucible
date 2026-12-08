// The Ref of a lap leaves the door as the result of its body.  A later lap
// ends the object that the Ref names, so the door refuses a result that holds
// a borrow.

#include <foundation/core/Index.h>
#include <foundation/core/LapSealed.h>

int main() {
    ::foundation::core::LapSealed<int, 2> laps{};
    auto const kept = laps.with_next_lap(
        ::foundation::core::Index<2>::check(0).expect("0 is below 2"), []() noexcept { return 7; },
        [](::foundation::core::LapRef<int> lap) noexcept { return lap; });
    return **kept;
}
