// Negative-compile test. This file must fail to compile.
//
// The function reads a table through the Ref of one struct after it replaced the array
// of the table behind the Ref of a second struct.  It is correct for two tables.  The
// caller fills the two structs with one table, so the View names freed storage.
//
// Expected diagnostic: the call gives one object to two parameters.

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

using Rows = ::fixy::HeapArray<int>;

struct Table final {
    Rows rows{};
};
// Each struct holds a Ref of a table, with the brand of its place.
template <class TableRef>
struct Target final {
    TableRef table;
};
template <class TableRef>
struct Source final {
    TableRef table;
};

template <class To, class From>
[[nodiscard]] std::size_t replace_rows(Target<To> const& target, Source<From> const& source, Rows storage) noexcept {
    ::fixy::View<int const> const rows = source.table->rows.view();
    target.table->rows = std::move(storage);
    return rows.size();
}

[[maybe_unused]] std::size_t replace_rows_of_one_table(Rows rows, Rows storage) noexcept {
    Table table{std::move(rows)};
    auto const ref = ::fixy::to(table);
    return replace_rows(Target{ref}, Source{ref}, std::move(storage));
}

}  // namespace

int main() { return 0; }
