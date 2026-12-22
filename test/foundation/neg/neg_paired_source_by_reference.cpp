// Negative-compile test. This file must fail to compile.
//
// build takes the source by a reference to const.  A dependent could then keep
// a Ref of the source, which ends with the call, and no rule of the flow sees a
// borrow of a reference parameter that a member keeps.  So a build takes the
// source by value.
//
// Expected diagnostic: the build of the pair takes its source by a reference.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>

#include <cstddef>

using Rows = ::foundation::core::HeapArray<int>;
using Window = ::foundation::core::View<int const>;

inline void fill(::foundation::core::Paired<Rows, Window>& pair, Rows rows, Rows const& plan) noexcept {
    pair.replace(
        std::move(rows), plan.view(), [](int const& row) noexcept -> int { return row; },
        [](Window all, auto const&) noexcept -> Window { return all; });
}

int main() {}
