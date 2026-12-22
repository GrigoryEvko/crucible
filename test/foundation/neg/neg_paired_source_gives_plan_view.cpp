// Negative-compile test. This file must fail to compile.
//
// The source of a build gives a View of the plan, and build gives that View as
// the dependent, in place of a View of the owner.  The plan can end before the
// pair.  So a source gives values that hold no borrow.
//
// Expected diagnostic: the result of the source holds a borrow.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>

#include <cstddef>

using Rows = ::foundation::core::HeapArray<int>;
using Window = ::foundation::core::View<int const>;

inline void fill(::foundation::core::Paired<Rows, Window>& pair, Rows rows, Rows const& plan) noexcept {
    pair.replace(
        std::move(rows), plan.view(), [&plan](int const&) noexcept -> Window { return plan.view(); },
        [](Window, auto views) noexcept -> Window { return views.at(0); });
}

int main() {}
