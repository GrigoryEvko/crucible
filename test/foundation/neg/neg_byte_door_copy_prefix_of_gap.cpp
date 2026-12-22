// A copy of the first elements of a View into an array of a class with a gap.
// The value doors of an array ask the same rule as copy().

#include <foundation/core/Array.h>
#include <foundation/core/Number.h>

#include <cstdint>

struct WithGap {
    std::uint8_t tag = 0;
    std::uint32_t word = 0;
};

inline void copy_prefix(::foundation::core::FixedArray<WithGap, 4>& target,
                        ::foundation::core::View<WithGap const> source) {
    target.copy_prefix_at(::foundation::core::Ranged<0, 3>::constant<0>(), source);
}

int main() {}
