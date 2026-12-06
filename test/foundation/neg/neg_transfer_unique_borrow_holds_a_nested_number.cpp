// A class states refers_unique{}, and its member holds only a number at one
// more depth.  No pointer and no reference at any depth names the object that
// it borrows, so the walk of the parts of a type stops the build, as for a
// number in the class itself.

#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>

#include <cstdint>

struct Descriptor {
    std::uint32_t number = 0;
    std::uint32_t generation = 0;
};

struct[[= ::foundation::transfer::refers_unique{}]] NestedNumberRef {
    Descriptor descriptor{};
};

int main() { return ::foundation::core::HoldsNoBorrow<NestedNumberRef> ? 1 : 0; }
