// The make of build_array of an epoch captures a linear end by move.  The door
// calls the make for each element with no consume, so the end would end with
// the make.  The linear twin of the door refuses the make, and gives its
// reason (LinearBody of foundation/core/DoorGates.h).

#include <foundation/Linear.h>
#include <foundation/alloc/EpochArena.h>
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

struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
    };
    ::foundation::alloc::EpochArena<Scratch> scratch = ::foundation::alloc::mint_epoch_arena<Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
};
using ScratchEpoch = ::foundation::alloc::Epoch<::foundation::alloc::EpochOf<Owner::Scratch>>;

int main() {
    Owner owner{};
    return owner.scratch.with_epoch([](ScratchEpoch& epoch) noexcept -> int {
        End end{2};
        epoch.build_array<int>(::foundation::effects::testing::test().alloc, ::foundation::core::ElementCount{2},
                               [held = std::move(end)](::foundation::core::RunStart) noexcept { return held.handle; });
        return 0;
    });
}
