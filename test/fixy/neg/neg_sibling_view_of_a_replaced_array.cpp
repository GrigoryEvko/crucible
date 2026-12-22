// Negative-compile test. This file must fail to compile.
//
// The class holds an array and a View of it, and grow() gives the array new
// storage.  So total() after grow() reads freed storage.  Each member function
// alone is correct, so the store of the View in the constructor is the finding.
//
// Expected diagnostic: the store keeps a borrow of a member of the same object.

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

using Rows = ::fixy::HeapArray<int>;

class Table final {
public:
    explicit Table(Rows rows) noexcept : rows_{std::move(rows)}, first_{rows_.view()} {}
    void grow(Rows rows) noexcept { rows_ = std::move(rows); }
    [[nodiscard]] std::size_t total() const noexcept { return first_.size(); }

private:
    Rows rows_;
    ::fixy::View<int const> first_;
};

[[maybe_unused]] std::size_t read_after_grow(Rows rows, Rows more) noexcept {
    Table table{std::move(rows)};
    table.grow(std::move(more));
    return table.total();
}

}  // namespace

int main() { return 0; }
