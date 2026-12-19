// The body of an epoch captures a const Ref of the owner of the arena.  C++
// const is shallow: the Ref is const, and the owner that it names is not.
// Through it, the body could open a second epoch of the same arena.  The gate
// of with_epoch refuses the capture at compile time.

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
    auto const owner_ref = ::foundation::core::to(owner);
    return owner.scratch.with_epoch(
        [owner_ref](::foundation::alloc::Epoch<::foundation::alloc::EpochOf<Owner::Scratch>>& epoch) noexcept {
            static_cast<void>(owner_ref);
            return *epoch.make<int>(::foundation::effects::testing::test().alloc, 5);
        });
}
