// Negative-compile test. This file must fail to compile.
//
// A class can hold a value of its type argument in an array of bytes, and no
// member names the argument.  It states no ownership.  Its argument is a
// view, which no member shows, so the gate ArenaKeeps would keep a borrow in
// an arena that outlives its object.  The gate reads the parts of the class,
// and the class stops the build there (refuse_unstated_raw_words_ of
// foundation/core/TypeParts.h).
//
// Expected diagnostic: the class holds raw words and names no type argument
// that can hold a value.

#include <foundation/core/BumpArena.h>
#include <foundation/core/Text.h>

namespace {
struct[[= ::foundation::brand::arena_family_brand{}]] TestFamily final {};

template <class Held, class Bytes = unsigned char[sizeof(Held)]>
class RawCell {
    alignas(Held) Bytes bytes_{};
};
}  // namespace

int main() {
    constexpr bool is_kept = ::foundation::core::ArenaKeeps<RawCell<::foundation::core::TextView>, TestFamily>;
    return is_kept ? 0 : 1;
}
