// Negative compile test.  This file must fail to compile.
//
// The body of update carries the value of an older Stale in a capture, and the grade of
// the changed value would not know its age.  update takes only a body with no state, and
// update_from takes the older value with its grade (StaleUpdate of fixy/Stale.h).

#include <fixy/Ctx.h>
#include <fixy/Stale.h>

int main() {
    ::fixy::Stale<int> current{};
    ::fixy::Stale<int> const old{};
    current.update([older = old.peek()](int& value) noexcept { value = older; });
    return current.peek();
}
