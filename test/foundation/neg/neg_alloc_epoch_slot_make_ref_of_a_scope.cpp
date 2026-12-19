// The slot of an epoch builds an object that holds a Ref of the arena of a
// scope.  The scope can end before the epoch, so the Ref would dangle.  make of
// a slot refuses a scope brand in an object of another arena (objects of an
// arena of foundation/core/BumpArena.h).  The epoch opens in the scope, so its
// plan can name the type of the Ref.

#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <type_traits>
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
using ScratchEpoch = ::foundation::alloc::Epoch<::foundation::alloc::EpochOf<Owner::Scratch>>;

int main() {
    Owner owner{};
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::with_bump_arena(
        alloc, ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096},
        [&owner, alloc](auto& arena) noexcept {
            auto const value = arena.template make<int>(alloc, 3);
            using Held = std::remove_const_t<decltype(value)>;
            using HeldSlot = ::foundation::alloc::EpochSlot<Held, ::foundation::alloc::EpochOf<Owner::Scratch>>;
            owner.scratch.template with_epoch<::foundation::alloc::EpochPlan<Held>>(
                [value, alloc](ScratchEpoch& /*epoch*/, HeldSlot slot) noexcept {
                    auto const made = std::move(slot).make(alloc, value);
                    static_cast<void>(made);
                });
        });
    return 0;
}
