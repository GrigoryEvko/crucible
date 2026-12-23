// Negative-compile test. This file must fail to compile.
//
// The function takes a Ref of an object of its caller.  A member function of that object
// keeps a View of the array that it takes, and the array is a local.  So the object
// borrows the array after the array ended.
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

struct WindowBrand final {};

[[maybe_unused]] void show_rows_that_end_here(::fixy::Ref<Window, WindowBrand> window) noexcept {
    Rows const rows{};
    window->show(rows);
}

}  // namespace

int main() { return 0; }
