// A FixedArray of 64 elements whose element holds 7 bytes of padding.  With
// -ftrivial-auto-var-init=zero, GCC clears each padding hole of each element
// of an automatic list with a store of its own, and it makes no loop of the
// stores.  The body of the array refuses a list of more than
// padded_list_limit such elements (PaddedListFits of foundation/core/Scalar.h).

#include <foundation/core/Array.h>

#include <cstdint>

struct Padded {
    std::uint64_t wide = 0;
    std::uint8_t narrow = 0;
};

int main() { return sizeof(::foundation::core::FixedArray<Padded, 64>) == 0 ? 1 : 0; }
