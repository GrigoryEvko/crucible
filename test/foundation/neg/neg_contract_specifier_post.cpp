// The contract rule of the tree rejects a P2900 `post` specifier on a
// function.  CRUCIBLE_POST of foundation/contracts/Post.h replaces it, before
// each return statement.  The quarantine plugin of utils/tools/quarantine/
// applies the rule in each build.
//
// The function is not noexcept.  On a specifier of a noexcept function in a
// unit with no exceptions, GCC 16 ends with an internal error in
// gimplify_return_expr, before the plugin gives its error.

namespace {

[[nodiscard]] int doubled(int const value) post(result : result == value * 2) { return value * 2; }

}  // namespace

int main() { return doubled(1) - 2; }
