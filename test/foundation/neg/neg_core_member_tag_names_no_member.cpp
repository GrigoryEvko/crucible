// A named class nests a member tag, and no member of the class is an arena of
// the tag.  The read of the parts of the class (foundation/core/TypeParts.h)
// stops the build.

#include <foundation/Brand.h>
#include <foundation/core/Choice.h>

struct Holder {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {};
    int count = 0;
};

int main() { return ::foundation::core::HoldsNoBorrow<Holder> ? 1 : 0; }
