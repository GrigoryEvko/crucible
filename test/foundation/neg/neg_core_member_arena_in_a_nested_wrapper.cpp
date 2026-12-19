// A member of a named class holds an arena of a member tag at the second depth
// of the type arguments of a class template that holds its argument by value.
// The member tag names the one arena that the class holds as a member of the
// arena type itself.  The read of the parts of the class
// (foundation/core/TypeParts.h) reads each depth, and stops the build.

#include <foundation/Brand.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Choice.h>

template <class Value>
struct Wrapper {
    Value value;
};

struct Holder {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
    };
    Wrapper<Wrapper<::foundation::alloc::EpochArena<Scratch>>> scratch;
};

int main() { return ::foundation::core::HoldsNoBorrow<Holder> ? 1 : 0; }
