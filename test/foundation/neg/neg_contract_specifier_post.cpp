// The contract rule of the tree rejects a P2900 `post` specifier on a
// function.  CRUCIBLE_POST of foundation/contracts/Post.h replaces it, before
// each return statement.  The quarantine plugin of utils/tools/quarantine/
// applies the rule in each build.
//
// The function is noexcept, as each function of the tree is, and the unit
// has no exceptions.  The patch 0015 of utils/toolchain/gcc/patches lets
// GCC 16 compile that form, so the plugin gives its error.

namespace {

[[nodiscard]] int doubled(int const value) noexcept post(result : result == value * 2) { return value * 2; }

}  // namespace

int main() { return doubled(1) - 2; }
