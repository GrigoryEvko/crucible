// A fill of a run with a class that has a gap.  A fill makes one copy of the
// value for each element, so it refuses each element that a copy refuses.

#include <foundation/core/Region.h>

#include <cstdint>

struct WithGap {
    std::uint8_t tag = 0;
    std::uint32_t word = 0;
};

inline void fill_gaps(::foundation::core::View<WithGap> target, WithGap const& value) {
    ::foundation::core::fill(target, value);
}

int main() {}
