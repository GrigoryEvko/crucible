// Negative compile test.  This file must fail to compile.
//
// The class holds the words of a key and a count that threads write.  A memset of the
// whole class is a plain store to the count, so zeroize_bytes refuses the class.  The
// member with the words of the key alone is a correct argument (HoldsSharedCell of
// foundation/core/ByteFacts.h).

#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Zeroize.h>

#include <cstdint>

namespace {
struct CountedKey {
    ::foundation::core::FixedArray<std::uint64_t, 4> words{};
    ::foundation::core::Atomic<std::uint64_t> uses{};
};
}  // namespace

int main() {
    CountedKey key{};
    ::foundation::core::zeroize_bytes(key);
    return 0;
}
