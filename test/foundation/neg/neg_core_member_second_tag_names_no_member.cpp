// A named class nests two member tags, and only one member arena names a tag.
// The read of the parts of the class (foundation/core/TypeParts.h) stops the
// build at the second tag.

#include <foundation/Brand.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Choice.h>

#include <cstddef>

struct Holder {
    struct[[= ::foundation::brand::arena_member_brand{}]] Named final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
    };
    struct[[= ::foundation::brand::arena_member_brand{}]] Spare final {};
    ::foundation::alloc::EpochArena<Named> named = ::foundation::alloc::mint_epoch_arena<Named>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
};

int main() { return ::foundation::core::HoldsNoBorrow<Holder> ? 1 : 0; }
