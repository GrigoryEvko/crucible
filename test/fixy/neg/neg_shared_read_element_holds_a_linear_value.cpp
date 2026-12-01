// The read door with_element of a SharedRead calls one of its two arms with
// no consume of the captures of the arm.  An arm that holds a linear value by
// value would end that value with no door, after the call.  The linear twin of
// the door refuses such arms, and gives its reason (ArmsHoldNoLinearValue of
// foundation/core/DoorGates.h).

#include <fixy/SharedRegion.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <utility>

namespace {
struct Cache final {};
struct ReadBrand final {};
struct Kept final {
    using permission_row = ::foundation::effects::Row<>;
};

[[maybe_unused]] int read(::fixy::SharedRead<int, Cache, ReadBrand> const& shared) noexcept {
    auto kept = ::foundation::permissions::mint_permission_root<Kept>();
    return shared.with_element(
        std::size_t{0}, [](int const& element) noexcept { return element; },
        [held = std::move(kept)]() noexcept { return 0; });
}
}  // namespace

int main() { return 0; }
