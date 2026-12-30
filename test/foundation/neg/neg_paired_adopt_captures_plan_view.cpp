// Negative-compile test. This file must fail to compile.
//
// The fill of adopt captures a View of the plan and writes it into the dependent,
// in place of a View of the owner.  The plan can end before the pair.  So a fill
// holds no borrow.
//
// Expected diagnostic: the fill of the pair holds a borrow.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>

#include <cstddef>

using Rows = ::foundation::core::HeapArray<int>;
using Window = ::foundation::core::View<int const>;

inline void give_rows(::foundation::core::Paired<Rows, Window>& pair, Rows rows, Rows const& plan) noexcept {
    Window const other = plan.view();
    pair.adopt(
        std::move(rows), plan.view(), [](int const& row) noexcept -> int { return row; },
        [other](Window, Window& window, auto) noexcept { window = other; });
}

int main() {}
