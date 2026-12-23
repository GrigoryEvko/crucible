// Negative-compile test. This file must fail to compile.
//
// An arm of match keeps its payload, a View, in a member of the object of keep().  So
// the object borrows the array of the caller, and the read after the end of the array
// reads freed storage.
//
// Expected diagnostic: the read uses a borrow of the array after its end.

#include <fixy/Core.h>

namespace {

using Rows = ::fixy::HeapArray<int>;
using RowsView = ::fixy::View<int const>;

class Window final {
public:
    void keep(::fixy::Option<RowsView> const& rows) noexcept {
        rows.match([this](RowsView view) noexcept { rows_ = view; }, []() noexcept {});
    }
    [[nodiscard]] std::size_t total() const noexcept { return rows_.size(); }

private:
    RowsView rows_{};
};

[[maybe_unused]] std::size_t read_after_the_end_of_the_rows() noexcept {
    Window window{};
    {
        Rows const rows{};
        window.keep(::fixy::some(rows.view()));
    }
    return window.total();
}

}  // namespace

int main() { return 0; }
