// Negative-compile test. This file must fail to compile.
//
// index() stores a View of the array of the same object in a different member, and
// grow() gives the array new storage.  So total() after the two reads freed
// storage.  The store of index() is the finding.
//
// Expected diagnostic: the store keeps a borrow of a member of the same object.

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

using Rows = ::fixy::HeapArray<int>;

class Table final {
public:
    void index() noexcept { first_ = rows_.view(); }
    void grow(Rows rows) noexcept { rows_ = std::move(rows); }
    [[nodiscard]] std::size_t total() const noexcept { return first_.size(); }

private:
    Rows rows_{};
    ::fixy::View<int const> first_{};
};

[[maybe_unused]] std::size_t read_after_grow(Rows rows) noexcept {
    Table table{};
    table.index();
    table.grow(std::move(rows));
    return table.total();
}

}  // namespace

int main() { return 0; }
