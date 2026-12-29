// Negative compile test.  This file must fail to compile.
//
// load_aligned promises the alignment of the register to the compiler, and the address of
// a word has the alignment of the word alone.  Nothing checks the promise, so a caller
// with an address finds no such door (foundation/Simd.h).

#include <foundation/Simd.h>
#include <foundation/core/Array.h>
#include <foundation/core/Index.h>

#include <cstdint>

int main() {
    ::foundation::core::FixedArray<std::uint64_t, 16> const words{};
    ::foundation::simd::load_aligned<::foundation::simd::u64x8>(&words.at(::foundation::core::index<1>()));
    return 0;
}
