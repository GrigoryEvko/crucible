// Negative compile test.  This file must fail to compile.
//
// The body takes the value by value, so it adds one to a copy, and the graded value
// keeps its old number with no word of an error.  update takes only a body that takes
// the value as T& (StaleUpdate of fixy/Stale.h).

#include <fixy/Ctx.h>
#include <fixy/Stale.h>

int main() {
    ::fixy::Stale<int> current{};
    current.update([](int held) noexcept {
        held += 1;
        static_cast<void>(held);
    });
    return current.peek();
}
