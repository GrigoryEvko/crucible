// The body of an epoch writes a Ref of the epoch to an Option that it
// captures by reference.  The Ref outlives the epoch, so a read of it after
// the epoch reads ended bytes.  The gate of with_epoch refuses the capture at
// compile time.

#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Choice.h>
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
    ::foundation::core::Option<::foundation::core::Ref<int, ::foundation::alloc::EpochOf<Owner::Scratch>>> kept{};
    owner.scratch.with_epoch<::foundation::alloc::EpochPlan<int>>(
        [&kept](::foundation::alloc::Epoch<::foundation::alloc::EpochOf<Owner::Scratch>>& /*epoch*/,
                ::foundation::alloc::EpochSlot<int, ::foundation::alloc::EpochOf<Owner::Scratch>> slot) noexcept {
            kept = ::foundation::core::some(std::move(slot).make(::foundation::effects::testing::test().alloc, 5));
        });
    return kept.is_some() ? 1 : 0;
}
