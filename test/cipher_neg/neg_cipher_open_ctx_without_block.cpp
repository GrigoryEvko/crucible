// Negative compile test.  This file must fail to compile.
//
// Cipher::open refuses the cold startup context.  Opening creates the
// object directory and reads HEAD and the log from storage, which blocks.
// The row of the cold startup context admits IO but not Block, so the gate
// refuses it.  The function takes the set and the key as parameters, so
// nothing here builds them.

#include <crucible/Cipher.h>
#include <fixy/Ctx.h>

namespace {

[[maybe_unused]] void attempt(::foundation::os::RootSetRef const& roots, ::crucible::Cipher::RootKey key) {
    const auto source = ::foundation::effects::testing::init();
    const ::fixy::ColdInitCtx startup{source};
    auto cipher = ::crucible::Cipher::open(startup, source.alloc, roots, key);
    (void)cipher;
}

}  // namespace

int main() { return 0; }
