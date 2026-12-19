// A slot of an epoch builds one object.  make takes the slot as an rvalue, so
// a make of a named slot with no move, which could run again on the same
// name, does not compile.

#include <foundation/alloc/EpochArena.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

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
    using IntSlot = ::foundation::alloc::EpochSlot<int, ::foundation::alloc::EpochOf<Owner::Scratch>>;
    return owner.scratch.with_epoch<::foundation::alloc::EpochPlan<int>>(
        [](ScratchEpoch& /*epoch*/, IntSlot slot) noexcept {
            slot.make(::foundation::effects::testing::test().alloc, 5);
            return 0;
        });
}
