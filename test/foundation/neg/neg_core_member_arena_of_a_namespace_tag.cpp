// A member of a named class is an arena of a member tag at namespace scope.
// A member tag is a nested class of the one class whose member arena it
// names.  The read of the parts of the class (foundation/core/TypeParts.h)
// stops the build.

#include <foundation/Brand.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>

#include <cstddef>

struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {};

struct Holder {
    ::foundation::core::BumpArena<Scratch> scratch = ::foundation::core::mint_bump_arena<Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
};

int main() { return ::foundation::core::HoldsNoBorrow<Holder> ? 1 : 0; }
