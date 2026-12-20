// Negative compile test.  This file must fail to compile.
//
// Cipher::open takes the key of a root with each right of a directory,
// because the store makes, lists, renames, removes and syncs the entries
// beneath its root.  The key of a root of a reader holds the lookup and the
// listing only, so the open refuses it.  The function takes the set and the
// key as parameters, so nothing here builds them.

#include <crucible/Cipher.h>
#include <fixy/Ctx.h>

namespace {

[[maybe_unused]] void attempt(::foundation::os::RootSetRef const& roots,
                              ::fixy::fs::RootKey<::fixy::fs::read_root_rights> key) {
    const ::fixy::TestRunnerCtx store_ctx{::foundation::effects::testing::test()};
    [[maybe_unused]] auto cipher = ::crucible::Cipher::open(store_ctx, store_ctx.cap().alloc, roots, key);
}

}  // namespace

int main() { return 0; }
