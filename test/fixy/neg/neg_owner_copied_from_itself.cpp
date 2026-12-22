// Negative-compile test. This file must fail to compile.
//
// copy_from takes a View of the array of a second table, gives its own array new
// storage, and then reads the View.  It is correct for two tables.  The call gives
// one table as both, so the View names freed storage.
//
// Expected diagnostic: the call gives one object to two parameters.

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

using Rows = ::fixy::HeapArray<int>;

class Table final {
public:
    explicit Table(Rows rows) noexcept : rows_{std::move(rows)} {}
    void copy_from(Table const& other, Rows storage) noexcept {
        ::fixy::View<int const> const source = other.rows_.view();
        rows_ = std::move(storage);
        total_ = source.size();
    }
    [[nodiscard]] std::size_t total() const noexcept { return total_; }

private:
    Rows rows_;
    std::size_t total_ = 0;
};

[[maybe_unused]] std::size_t copy_from_itself(Rows rows, Rows storage) noexcept {
    Table table{std::move(rows)};
    table.copy_from(table, std::move(storage));
    return table.total();
}

}  // namespace

int main() { return 0; }
