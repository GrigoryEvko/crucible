// Negative compile test.  This file must fail to compile.
//
// Cipher::open refuses a first argument that is not an execution context.
// A test capability source permits IO and Block, but it is only the
// source.  The gate reads the row of a context, and a source has no row,
// so a caller must build a context that claims the two effects.  The
// function takes the set and the key as parameters, so nothing here builds
// them.

#include <crucible/Cipher.h>

namespace {

[[maybe_unused]] void attempt(::foundation::os::RootSetRef const& roots, ::crucible::Cipher::RootKey key) {
    auto cipher = ::crucible::Cipher::open(::foundation::effects::testing::test(),
                                           ::foundation::effects::testing::test().alloc, roots, key);
    (void)cipher;
}

}  // namespace

int main() { return 0; }
