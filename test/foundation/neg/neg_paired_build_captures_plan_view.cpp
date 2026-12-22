// Negative-compile test. This file must fail to compile.
//
// build captures a View of the plan and gives it as the dependent, in place of
// a View of the owner.  The plan can end before the pair.  So a build holds no
// borrow.
//
// Expected diagnostic: the build of the pair holds a borrow.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>

#include <cstddef>

using Rows = ::foundation::core::HeapArray<int>;
using Window = ::foundation::core::View<int const>;

inline void fill(::foundation::core::Paired<Rows, Window>& pair, Rows rows, Rows const& plan) noexcept {
    Window const other = plan.view();
    pair.replace(
        std::move(rows), plan.view(), [](int const& row) noexcept -> int { return row; },
        [other](Window, auto) noexcept -> Window { return other; });
}

int main() {}
