// Negative-compile test. This file must fail to compile.
//
// An arm of match captures the member of an object and a local array by reference, and
// it gives the member a View of the array.  The array ends with the member function, and
// the object lives on in the caller.
//
// Expected diagnostic: the function stores a borrow of a local in an object that
// outlives it.

#include <fixy/Core.h>

namespace {

using Rows = ::fixy::HeapArray<int>;

class Window {
public:
    void show_rows_that_end_here(::fixy::Option<int> const& chosen) noexcept {
        Rows const rows{};
        chosen.match([this, &rows](int) noexcept { view_ = rows.view(); }, []() noexcept {});
    }
    [[nodiscard]] std::size_t size() const noexcept { return view_.size(); }

private:
    ::fixy::View<int const> view_{};
};

[[maybe_unused]] std::size_t read_the_window(::fixy::Option<int> const& chosen) noexcept {
    Window window{};
    window.show_rows_that_end_here(chosen);
    return window.size();
}

}  // namespace

int main() { return 0; }
