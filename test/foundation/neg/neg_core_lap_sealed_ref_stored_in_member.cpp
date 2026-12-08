// The body of a lap stores the Ref of the lap in a member of an object that it
// captures by reference.  The caller reads that member after the door, and a
// later lap ends the object that the Ref names, so the door refuses the body.

#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/LapSealed.h>

// An object that holds the Ref of a lap.
struct Keeper final {
    ::foundation::core::Option<::foundation::core::LapRef<int>> kept{};
};

int main() {
    ::foundation::core::LapSealed<int, 2> laps{};
    Keeper keeper{};
    laps.with_next_lap(
        ::foundation::core::Index<2>::check(0).expect("0 is below 2"), []() noexcept { return 7; },
        [&keeper](::foundation::core::LapRef<int> lap) noexcept {
            keeper.kept = ::foundation::core::Option<::foundation::core::LapRef<int>>::some(lap);
        });
    return keeper.kept.is_some() ? 1 : 0;
}
