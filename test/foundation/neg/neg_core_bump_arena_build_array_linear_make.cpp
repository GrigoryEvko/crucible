// The make of build_array of a BumpArena captures a linear end by move.  The
// door calls the make for each element with no consume, so the end would end
// with the make.  The linear twin of the door refuses the make, and gives its
// reason (LinearBody of foundation/core/DoorGates.h).

#include <foundation/Linear.h>
#include <foundation/core/BumpArena.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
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

struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};

int main() {
    ::foundation::core::BumpArena<Family> arena = ::foundation::core::mint_bump_arena<Family>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
    End end{2};
    arena.build_array<int>(::foundation::effects::testing::test().alloc, ::foundation::core::ElementCount{2},
                           [held = std::move(end)](::foundation::core::RunStart) noexcept { return held.handle; });
    return 0;
}
