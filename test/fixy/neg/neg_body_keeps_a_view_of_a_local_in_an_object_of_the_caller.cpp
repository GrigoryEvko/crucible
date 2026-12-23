// Negative-compile test. This file must fail to compile.
//
// A member function keeps a View of the array that it takes, and its parameter has no
// mark.  The caller gives it a local array and an object of its own caller.  So the
// object borrows the array after the array ended.
//
// Expected diagnostic: the function stores a borrow of a local in an object that
// outlives it.

#include <fixy/Core.h>

namespace {

using Rows = ::fixy::HeapArray<int>;

class Window {
public:
    void show(Rows const& rows) noexcept { view_ = rows.view(); }
    [[nodiscard]] std::size_t size() const noexcept { return view_.size(); }

private:
    ::fixy::View<int const> view_{};
};

[[maybe_unused]] void show_rows_that_end_here(Window& window) noexcept {
    Rows const rows{};
    window.show(rows);
}

}  // namespace

int main() { return 0; }
