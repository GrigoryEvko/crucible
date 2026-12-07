// A FixedArray of 8 lists of 8 elements whose element holds 7 bytes of
// padding.  Each list alone holds 8 padded elements, but the outer array
// holds one list of 64 of them, and GCC clears each padding hole of each
// with a store of its own.  The body of the outer array counts the product,
// and it refuses a list of more than padded_list_limit padded elements
// (PaddedListFits of foundation/core/Scalar.h).

#include <foundation/core/Array.h>

#include <cstdint>

struct Padded {
    std::uint64_t wide = 0;
    std::uint8_t narrow = 0;
};

using Row = ::foundation::core::FixedArray<Padded, 8>;

int main() { return sizeof(::foundation::core::FixedArray<Row, 8>) == 0 ? 1 : 0; }
