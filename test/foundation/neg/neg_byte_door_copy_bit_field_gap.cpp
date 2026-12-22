// A copy of a run of a class whose bit-fields do not fill their byte.  The bits
// that no member names hold what an earlier value left there.

#include <foundation/core/Region.h>

#include <cstdint>

struct WithBitGap {
    std::uint8_t low : 3 = 0;
    std::uint8_t high : 3 = 0;
};

inline void copy_bits(::foundation::core::View<WithBitGap> target, ::foundation::core::View<WithBitGap const> source) {
    ::foundation::core::copy(target, source);
}

int main() {}
