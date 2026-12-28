// Negative compile test.  This file must fail to compile.
//
// The tree states the two operands of each combine, and not the sequence of the calls.
// This combine adds the count of its calls to each result, so the result depends on
// that sequence.  Its call is not const, so the door refuses it (WritingTreeCombine of
// foundation/core/Reduce.h).

#include <foundation/core/Array.h>
#include <foundation/core/Reduce.h>

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    auto const reduced = ::foundation::core::reduce_by_tree(
        values.view(),
        [calls = 0](int const& left, int const& right) mutable noexcept { return left + right + calls++; });
    return reduced.is_some() ? 0 : 1;
}
