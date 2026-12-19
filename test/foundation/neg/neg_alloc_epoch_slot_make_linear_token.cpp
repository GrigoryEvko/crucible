// The slot of an epoch builds a linear end in the epoch.  The epoch ends no
// object, so the end would end with the epoch, with no consume.  make of a
// slot refuses a type that holds a linear value (CanMakeInArena).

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

int main() {
    Owner owner{};
    using ScratchEpoch = ::foundation::alloc::Epoch<::foundation::alloc::EpochOf<Owner::Scratch>>;
    using EndSlot = ::foundation::alloc::EpochSlot<End, ::foundation::alloc::EpochOf<Owner::Scratch>>;
    return owner.scratch.with_epoch<::foundation::alloc::EpochPlan<End>>(
        [](ScratchEpoch& /*epoch*/, EndSlot slot) noexcept -> int {
            auto const end = std::move(slot).make(::foundation::effects::testing::test().alloc, End{7});
            return end->handle;
        });
}
