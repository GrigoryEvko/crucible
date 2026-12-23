// A lattice over a comparison with <=.  The comparison has the signature of an
// order, and it puts each of two equal values before the other, so leq would be
// false for two equal values.  It states no total order, so MonotoneLattice
// refuses it.

#include <foundation/algebra/lattices/MonotoneLattice.h>

namespace {
struct NotStrict {
    [[nodiscard]] constexpr bool operator()(int left, int right) const noexcept { return left <= right; }
};
}  // namespace

int main() { return static_cast<int>(sizeof(::foundation::algebra::lattices::MonotoneLattice<int, NotStrict>)); }
