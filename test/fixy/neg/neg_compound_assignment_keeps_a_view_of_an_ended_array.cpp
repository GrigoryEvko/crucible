// Negative-compile test. This file must fail to compile.
//
// The compound operator appends a View of the array that it takes to a list.  So the
// object borrows the array, and the read after the end of the array reads freed
// storage.
//
// Expected diagnostic: the read uses a borrow of the array after its end.

#include <fixy/Core.h>

namespace {

using Rows = ::fixy::HeapArray<int>;

class Windows final {
public:
    Windows& operator+=(Rows const& rows) noexcept {
        static_cast<void>(windows_.append(rows.view()));
        return *this;
    }
    [[nodiscard]] std::size_t count() const noexcept { return windows_.size(); }

private:
    ::fixy::FixedList<::fixy::View<int const>, 4> windows_{};
};

[[maybe_unused]] std::size_t read_after_the_end_of_the_rows() noexcept {
    Windows windows{};
    {
        Rows const rows{};
        windows += rows;
    }
    return windows.count();
}

}  // namespace

int main() { return 0; }
