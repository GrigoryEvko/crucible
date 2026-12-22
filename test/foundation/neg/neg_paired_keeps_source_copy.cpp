// Negative-compile test. This file must fail to compile.
//
// build copies the source.  A copy holds a View of the plan and the address of the
// closure of the caller, so a dependent that keeps one reads the two after their
// end.  A source has no copy and no move.
//
// Expected diagnostic: a source of values stays in the build that it serves.

#include <foundation/core/Array.h>
#include <foundation/core/Paired.h>

#include <cstddef>

using Rows = ::foundation::core::HeapArray<int>;
using Window = ::foundation::core::View<int const>;

struct SameRow final {
    int operator()(int const& row) const noexcept { return row; }
};
using Source = ::foundation::core::ValueSource<int, SameRow>;

inline void fill(::foundation::core::Paired<Rows, Window>& pair, Rows rows, Rows const& plan) noexcept {
    pair.replace(std::move(rows), plan.view(), SameRow{}, [](Window all, Source source) noexcept -> Window {
        Source const kept = source;
        return kept.size() == 1 ? all : Window{};
    });
}

int main() {}
