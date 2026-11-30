// Negative-compile test. This file must fail to compile.
//
// A class can hold a value of its type argument in an array of bytes, and no
// member names the argument.  It states no ownership.  Its argument is a
// view, which no member shows, so the gate HoldsNoBorrow would pass a borrow
// in the bytes.  The gate reads the parts of the class, and the class stops
// the build there (refuse_unstated_raw_words_ of foundation/core/TypeParts.h).
//
// Expected diagnostic: the class holds raw words and names no type argument
// that can hold a value.

#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>

namespace {
template <class Held, class Bytes = unsigned char[sizeof(Held)]>
class RawCell {
    alignas(Held) Bytes bytes_{};
};
}  // namespace

int main() {
    constexpr bool is_clear = ::foundation::core::HoldsNoBorrow<RawCell<::foundation::core::TextView>>;
    return is_clear ? 0 : 1;
}
