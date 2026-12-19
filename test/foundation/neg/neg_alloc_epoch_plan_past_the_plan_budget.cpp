// A tag that states a plan budget bounds each plan of its epochs by it, so a
// unit that cannot read the budget of the tag still checks the plan at compile
// time.  The slot of one word takes the word and its alignment, 16 bytes, of a
// plan budget of 8 bytes.

#include <foundation/alloc/EpochArena.h>

#include <cstddef>
#include <cstdint>

struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
        static consteval ::foundation::core::ByteCount epoch_plan_budget() noexcept {
            return ::foundation::core::ByteCount{8};
        }
    };
    ::foundation::alloc::EpochArena<Scratch> scratch = ::foundation::alloc::mint_epoch_arena<Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
};

int main() {
    Owner owner{};
    using ScratchEpoch = ::foundation::alloc::Epoch<::foundation::alloc::EpochOf<Owner::Scratch>>;
    using WordSlot = ::foundation::alloc::EpochSlot<std::uint64_t, ::foundation::alloc::EpochOf<Owner::Scratch>>;
    return owner.scratch.with_epoch<::foundation::alloc::EpochPlan<std::uint64_t>>(
        [](ScratchEpoch& /*epoch*/, WordSlot /*slot*/) noexcept { return 0; });
}
