// The end of an epoch ends each byte that the epoch gave out during the
// body, so a Ref of an object of the epoch must not leave it as the result.

#include <foundation/alloc/EpochArena.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <utility>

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
    static_cast<void>(owner.scratch.with_epoch<::foundation::alloc::EpochPlan<int>>(
        [](::foundation::alloc::Epoch<::foundation::alloc::EpochOf<Owner::Scratch>>& /*epoch*/,
           ::foundation::alloc::EpochSlot<int, ::foundation::alloc::EpochOf<Owner::Scratch>> slot) noexcept {
            return std::move(slot).make(::foundation::effects::testing::test().alloc, 5);
        }));
    return 0;
}
