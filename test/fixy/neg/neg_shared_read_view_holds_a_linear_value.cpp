// The read door with_view of a SharedRead calls its body with no consume of
// the captures of the body.  A body that holds a linear value by value would
// end that value with no door, after the call.  The linear twin of the door
// refuses such a body, and gives its reason (LinearBody of
// foundation/core/DoorGates.h).

#include <fixy/SharedRegion.h>
#include <foundation/core/Choice.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <utility>

namespace {
struct Cache final {};
struct ReadBrand final {};
struct Kept final {
    using permission_row = ::foundation::effects::Row<>;
};

[[maybe_unused]] std::size_t read(::fixy::SharedRead<int, Cache, ReadBrand> const& shared) noexcept {
    auto kept = ::foundation::permissions::mint_permission_root<Kept>();
    return shared.with_view(
        [held = std::move(kept)](::foundation::core::View<int const> run) noexcept { return run.size(); });
}
}  // namespace

int main() { return 0; }
