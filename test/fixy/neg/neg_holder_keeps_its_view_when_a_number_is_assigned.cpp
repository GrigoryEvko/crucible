// Negative-compile test. This file must fail to compile.
//
// The class has two assignment operators, and each one writes one member.  The
// assignment of a number leaves the View in place.  So the read after the end of
// the array reads freed storage.
//
// Expected diagnostic: the read uses a borrow of the array after its end.

#include <fixy/Core.h>

namespace {

using Rows = ::fixy::HeapArray<int>;

class Window final {
public:
    Window& operator=(::fixy::View<int const> rows) noexcept {
        rows_ = rows;
        return *this;
    }
    Window& operator=(int number) noexcept {
        number_ = number;
        return *this;
    }
    [[nodiscard]] std::size_t total() const noexcept { return rows_.size(); }
    [[nodiscard]] int number() const noexcept { return number_; }

private:
    ::fixy::View<int const> rows_{};
    int number_ = 0;
};

[[maybe_unused]] std::size_t read_after_the_end_of_the_rows() noexcept {
    Window window{};
    {
        Rows const rows{};
        window = rows.view();
        window = 1;
    }
    return window.total();
}

}  // namespace

int main() { return 0; }
