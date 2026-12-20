// Negative compile test.  This file must fail to compile.
//
// Cipher::open takes the key of its root in a root set, and no path.  The
// owner of the store plans its root, so only the mint of the set resolves
// the path of the root from /.  An absolute path in place of the key is
// refused.  The function takes the set by reference, so nothing here builds
// it.

#include <crucible/Cipher.h>
#include <fixy/Ctx.h>

namespace {

[[maybe_unused]] void attempt(::foundation::os::RootSetRef const& roots) {
    const ::fixy::TestRunnerCtx store_ctx{::foundation::effects::testing::test()};
    [[maybe_unused]] auto cipher = ::crucible::Cipher::open(store_ctx, store_ctx.cap().alloc, roots,
                                                            ::fixy::absolute_path("/tmp/crucible_neg_open_a_path"));
}

}  // namespace

int main() { return 0; }
