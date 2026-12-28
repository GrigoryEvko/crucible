// The bits of a wiped word are zero.  A bit_cast of the number 0 would give a
// heap this word as seen, past the constructors that make a live word.  The copy
// of a seen word is user-provided, so the bit_cast does not compile.

#include <foundation/alloc/Purge.h>

#include <cstdint>

int main() {
    ::foundation::alloc::SeenLook const seen = __builtin_bit_cast(::foundation::alloc::SeenLook, std::uint32_t{0});
    static_cast<void>(seen);
    return 0;
}
