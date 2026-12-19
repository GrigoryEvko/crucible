// The slot of an epoch builds an object that holds a Ref of a family arena.
// The body of the epoch can make that arena, and the arena then ends before the
// epoch, so the Ref would dangle.  An object of an epoch keeps only borrows of
// that epoch (objects of an arena of foundation/core/BumpArena.h).

#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Ref.h>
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
struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};

namespace {
struct Holder {
    ::foundation::core::Ref<int, Family> kept;
};
using HolderSlot = ::foundation::alloc::EpochSlot<Holder, ::foundation::alloc::EpochOf<Owner::Scratch>>;

void keep_a_ref_of_a_family(HolderSlot slot, ::foundation::core::Ref<int, Family> value) {
    auto const made = std::move(slot).make(::foundation::effects::testing::test().alloc, Holder{value});
    static_cast<void>(made);
}
}  // namespace

int main() {
    static_cast<void>(&keep_a_ref_of_a_family);
    return 0;
}
