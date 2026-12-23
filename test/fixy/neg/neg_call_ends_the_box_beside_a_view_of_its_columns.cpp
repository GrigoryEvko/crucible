// Negative-compile test. This file must fail to compile.
//
// The callee gets a ColumnsView of the columns in a Box, and the Box itself.  It puts a
// new Box in the place of the old one, so the columns end, and then it reads the rows.
//
// Expected diagnostic: the call reads a borrow of the Box after the callee ends it.

#include <fixy/Core.h>

#include <utility>

namespace {

struct Table {
    ::fixy::FixedColumns<4, int, long> columns{};
};
using Owner = ::fixy::Box<Table>;

int replace_then_read(::fixy::ColumnsView<int, long> rows, Owner& owner, Owner&& next) noexcept {
    owner = std::move(next);
    int total = 0;
    for (int const number : rows.column(::fixy::index<0>()))
        total += number;
    return total;
}

[[maybe_unused]] int read_the_old_rows(Owner& owner, Owner next) noexcept {
    return replace_then_read(owner->columns.view(), owner, std::move(next));
}

}  // namespace

int main() { return 0; }
