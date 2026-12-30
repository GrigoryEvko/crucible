// Negative-compile test. This file must fail to compile.
//
// The fill of adopt takes the source by a reference to const.  The dependent could
// then keep a Ref of the source, which ends with the call.  So a fill takes the
// source by value, as a build does.
//
// Expected diagnostic: the fill of the pair takes its source by a reference.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>

#include <cstddef>

using Rows = ::foundation::core::HeapArray<int>;
using Window = ::foundation::core::View<int const>;

inline void give_rows(::foundation::core::Paired<Rows, Window>& pair, Rows rows, Rows const& plan) noexcept {
    pair.adopt(
        std::move(rows), plan.view(), [](int const& row) noexcept -> int { return row; },
        [](Window all, Window& window, auto const&) noexcept { window = all; });
}

int main() {}
