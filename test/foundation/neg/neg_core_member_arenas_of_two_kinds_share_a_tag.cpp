// A named class holds a bump arena and an epoch arena of one member tag, so
// the two arenas share the brand.  The read of the parts of the class
// (foundation/core/TypeParts.h) stops the build at the second member.

#include <foundation/Brand.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Choice.h>

#include <cstddef>

struct Holder {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
    };
    ::foundation::core::BumpArena<Scratch> bump = ::foundation::core::mint_bump_arena<Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
    ::foundation::alloc::EpochArena<Scratch> epochs = ::foundation::alloc::mint_epoch_arena<Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
};

int main() { return ::foundation::core::HoldsNoBorrow<Holder> ? 1 : 0; }
