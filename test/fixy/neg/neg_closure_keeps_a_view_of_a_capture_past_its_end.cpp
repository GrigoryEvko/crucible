// Negative-compile test. This file must fail to compile.
//
// The closure captures an array and a View by reference, and its body gives the View the
// elements of the array.  So the View borrows the array after the call, and the read
// after the end of the array reads freed storage.
//
// Expected diagnostic: the read uses a borrow of the array after its end.

#include <fixy/Core.h>

namespace {

using Rows = ::fixy::HeapArray<int>;

[[maybe_unused]] std::size_t read_after_the_end_of_the_rows(::fixy::Option<int> const& chosen) noexcept {
    ::fixy::View<int const> window{};
    {
        Rows const rows{};
        chosen.match([&window, &rows](int) noexcept { window = rows.view(); }, []() noexcept {});
    }
    return window.size();
}

}  // namespace

int main() { return 0; }
