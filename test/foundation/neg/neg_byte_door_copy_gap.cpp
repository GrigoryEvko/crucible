// A copy of a run of a class with a gap between two members.  The bytes of the
// gap have no name, so they hold what an earlier value left there, and the copy
// would take them along.

#include <foundation/core/Region.h>

#include <cstdint>

struct WithGap {
    std::uint8_t tag = 0;
    std::uint32_t word = 0;
};

inline void copy_gaps(::foundation::core::View<WithGap> target, ::foundation::core::View<WithGap const> source) {
    ::foundation::core::copy(target, source);
}

int main() {}
