// Negative compile test.  This file must fail to compile.
//
// The array holds 16 words, and the load starts at word 9, so it would read one word past
// the end.  An address holds no count, so load refuses it.  A window of 8 words of the
// View is the correct argument, and its type holds the count (foundation/Simd.h).

#include <foundation/Simd.h>
#include <foundation/core/Array.h>
#include <foundation/core/Index.h>

#include <cstdint>

int main() {
    ::foundation::core::FixedArray<std::uint64_t, 16> const words{};
    ::foundation::simd::load<::foundation::simd::u64x8>(&words.at(::foundation::core::index<9>()));
    return 0;
}
