// The class has the array door of an arena, and it gives the same run at each request.  Two
// regions over it would write one element, each with a permission of its own.  The arena
// door of a region takes only a BumpArena, which gives new elements at each request
// (RegionArena of fixy/OwnedRegion.h).

#include <fixy/OwnedRegion.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <utility>

namespace {

struct Cache {
    using permission_row = ::foundation::effects::Row<>;
};

struct GivesOneRun {
    ::foundation::core::View<int> kept{};
    [[nodiscard]] ::foundation::core::View<int> array(::foundation::effects::Alloc, std::size_t, int) noexcept {
        return kept;
    }
};

}  // namespace

int main() {
    GivesOneRun arena{};
    auto region = ::fixy::mint_owned_region<int>(::foundation::effects::testing::test().alloc, arena,
                                                 ::foundation::core::ElementCount{2},
                                                 ::foundation::permissions::mint_permission_root<Cache>());
    auto token = std::move(region).release();
    (void)token;
    return 0;
}
