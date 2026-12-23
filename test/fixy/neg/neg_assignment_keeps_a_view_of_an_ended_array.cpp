// Negative-compile test. This file must fail to compile.
//
// The assignment operator keeps a View of the array that it takes.  So the object
// borrows the array, and the read after the end of the array reads freed storage.
//
// Expected diagnostic: the read uses a borrow of the array after its end.

#include <fixy/Core.h>

namespace {

using Rows = ::fixy::HeapArray<int>;

class Window final {
public:
    Window& operator=(Rows const& rows) noexcept {
        rows_ = rows.view();
        return *this;
    }
    [[nodiscard]] std::size_t total() const noexcept { return rows_.size(); }

private:
    ::fixy::View<int const> rows_{};
};

[[maybe_unused]] std::size_t read_after_the_end_of_the_rows() noexcept {
    Window window{};
    {
        Rows const rows{};
        window = rows;
    }
    return window.total();
}

}  // namespace

int main() { return 0; }
