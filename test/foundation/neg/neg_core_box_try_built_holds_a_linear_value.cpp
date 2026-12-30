// The build of try_mint_box_built captures a linear end by move.  The mint calls
// the build one time with no consume, and after a refusal it calls it never.  So
// the end would end with the build.  The linear twin of the mint (LinearBody of
// foundation/core/DoorGates.h) refuses the build with its reason.

#include <foundation/Linear.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace fc = ::foundation::core;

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
    End end{7};
    static_cast<void>(fc::try_mint_box_built<int>(::foundation::effects::testing::test().alloc,
                                                  [held = std::move(end)]() noexcept { return held.handle; }));
    return 0;
}
