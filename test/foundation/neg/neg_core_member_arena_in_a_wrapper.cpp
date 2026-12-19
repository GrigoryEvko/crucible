// A member of a named class holds an arena of a member tag inside a class
// template of the unit that holds its type argument by value.  The read of
// the parts of the class (foundation/core/TypeParts.h) reads the arena in the
// type argument, and stops the build.

#include <foundation/Brand.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Choice.h>

template <class Arena>
struct Wrapper {
    Arena arena;
};

struct Holder {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
    };
    Wrapper<::foundation::alloc::EpochArena<Scratch>> scratch;
};

int main() { return ::foundation::core::HoldsNoBorrow<Holder> ? 1 : 0; }
