// A member of a named class holds an epoch brand, and the class does not
// state the brand as its member brand_type.  The end of an epoch ends each
// byte of the brand, so the member would outlive them.  The read of the parts
// of the class (foundation/core/TypeParts.h) stops the build.

#include <foundation/Brand.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Choice.h>

struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {};

template <class Brand>
struct Stamp {
    int value = 0;
};

struct Holder {
    Stamp<::foundation::alloc::EpochOf<Scratch>> stamp{};
};

int main() { return ::foundation::core::HoldsNoBorrow<Holder> ? 1 : 0; }
