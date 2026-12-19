// A member of a named class is an arena of a member tag that a different
// class nests.  A member tag names the one arena of the class that nests it.
// The read of the parts of the class (foundation/core/TypeParts.h) stops the
// build.

#include <foundation/Brand.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Choice.h>

#include <cstddef>

struct Other {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
    };
    ::foundation::alloc::EpochArena<Scratch> scratch = ::foundation::alloc::mint_epoch_arena<Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
};

struct Holder {
    ::foundation::alloc::EpochArena<Other::Scratch> scratch = ::foundation::alloc::mint_epoch_arena<Other::Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
};

int main() { return ::foundation::core::HoldsNoBorrow<Holder> ? 1 : 0; }
