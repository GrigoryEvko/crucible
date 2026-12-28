// Negative compile test.  This file must fail to compile.
//
// The combine has two calls.  The const one can throw, and the noexcept one writes a
// count.  The tree takes only a const call with no throw, so it refuses the combine with
// the reason of a call that writes (WritingTreeCombine of foundation/core/Reduce.h).

#include <foundation/core/Array.h>
#include <foundation/core/Reduce.h>

namespace {
struct CountsWithNoThrow {
    int calls = 0;
    constexpr int operator()(int const& left, int const& right) noexcept { return left + right + calls++; }
    constexpr int operator()(int const& left, int const& right) const { return left + right; }
};
}  // namespace

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    auto const reduced = ::foundation::core::reduce_by_tree(values.view(), CountsWithNoThrow{});
    return reduced.is_some() ? 0 : 1;
}
