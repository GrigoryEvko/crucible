// A named class states one epoch brand as its member brand_type, and a member
// holds the epoch brand of a different tag in an Option.  The read of the
// parts of the class (foundation/core/TypeParts.h) stops the build.

#include <foundation/Brand.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>

struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] First final {};
    struct[[= ::foundation::brand::arena_member_brand{}]] Second final {};
};

template <class Brand>
struct Stamp {
    int value = 0;
};

struct Holder {
    using brand_type = ::foundation::core::EpochOf<Owner::First>;
    Stamp<::foundation::core::EpochOf<Owner::First>> first{};
    ::foundation::core::Option<Stamp<::foundation::core::EpochOf<Owner::Second>>> second{};
};

int main() { return ::foundation::core::HoldsNoBorrow<Holder> ? 1 : 0; }
