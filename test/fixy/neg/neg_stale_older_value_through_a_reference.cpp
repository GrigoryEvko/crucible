// Negative compile test.  This file must fail to compile.
//
// The write puts a value that is five steps behind under the grade of a fresh one, and
// each later reader takes it as fresh.  Stale gives no mutable reference, so the write
// finds no door (fixy/Stale.h).

#include <fixy/Ctx.h>
#include <fixy/Stale.h>

namespace {
void replace(::fixy::Stale<int>& current, ::fixy::Stale<int> const& old) noexcept { current.peek_mut() = old.peek(); }
}  // namespace

int main() {
    ::fixy::Stale<int> current{};
    ::fixy::Stale<int> const old{};
    replace(current, old);
    return current.peek();
}
