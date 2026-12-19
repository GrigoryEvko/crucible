// The plan of an epoch takes the first bytes of the epoch before the body
// runs, and the budget of the tag bounds each epoch.  A plan whose bytes pass
// the budget of the tag could not take its slots, so with_epoch refuses it at
// compile time.  The slot of one word takes the word and its alignment, 16
// bytes, of a budget of 8 bytes.

#include <foundation/alloc/EpochArena.h>

#include <cstddef>
#include <cstdint>

struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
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
