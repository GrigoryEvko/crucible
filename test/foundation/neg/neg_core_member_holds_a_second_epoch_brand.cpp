// A named class states one epoch brand as its member brand_type, and a member
// holds the epoch brand of a different tag in an Option.  The read of the
// parts of the class (foundation/core/TypeParts.h) stops the build.

#include <foundation/Brand.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Choice.h>

struct[[= ::foundation::brand::arena_member_brand{}]] First final {};
struct[[= ::foundation::brand::arena_member_brand{}]] Second final {};

template <class Brand>
struct Stamp {
    int value = 0;
};

struct Holder {
    using brand_type = ::foundation::alloc::EpochOf<First>;
    Stamp<::foundation::alloc::EpochOf<First>> first{};
    ::foundation::core::Option<Stamp<::foundation::alloc::EpochOf<Second>>> second{};
};

int main() { return ::foundation::core::HoldsNoBorrow<Holder> ? 1 : 0; }
