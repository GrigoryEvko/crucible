// Negative-compile test. This file must fail to compile.
//
// The cursor replaces its array in each call and gives a View of the new one.  The loop
// reads the View of the first call after the call of the step, so it reads an array that
// ended.
//
// Expected diagnostic: the read uses a borrow of the cursor after a later call of it.

#include <fixy/Core.h>

namespace {

using Row = ::fixy::View<int const>;

class Rows {
public:
    [[nodiscard]] Row next() & noexcept {
        numbers_ = ::fixy::HeapArray<int>{};
        return numbers_.view();
    }

private:
    ::fixy::HeapArray<int> numbers_{};
};

[[maybe_unused]] std::size_t count_the_first_row_again(Rows& rows) noexcept {
    std::size_t total = 0;
    Row const first = rows.next();
    for (Row row = rows.next(); row.size() != 0; row = rows.next())
        total += first.size();
    return total;
}

}  // namespace

int main() { return 0; }
