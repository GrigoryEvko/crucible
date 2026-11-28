// A body of build_fixed_array captures a reference to an object of more than
// 512 classes.  The walk of the gate takes at most 512 types from one root
// (walk_node_bound of foundation/core/TypeWalk.h), so the constant evaluation
// of a gate stays in its limit.  A root that reaches more stops the build with
// one message that names the root.  The body captures the part that it writes.

#include <foundation/core/Array.h>
#include <foundation/core/Index.h>

namespace {

// One cell of a table of 24 rows and 24 columns.  Each cell is a class of its
// own.
template <int Row, int Column>
struct Cell {
    long value = 0;
};

// The cells of one row from the column 0 to Column.
template <int Row, int Column>
struct Cells : Cells<Row, Column - 1> {
    Cell<Row, Column> cell{};
};
template <int Row>
struct Cells<Row, 0> {
    Cell<Row, 0> cell{};
};

// The rows of the table from the row 0 to Row.
template <int Row>
struct Rows : Rows<Row - 1> {
    Cells<Row, 23> cells{};
};
template <>
struct Rows<0> {
    Cells<0, 23> cells{};
};

using Table = Rows<23>;

}  // namespace

int main() {
    Table table{};
    ::foundation::core::FixedArray<int, 4> const built =
        ::foundation::core::build_fixed_array<int, 4>([&table](auto run) noexcept {
            table.cells.cell.value = 1;
            for (int& element : run) {
                element = 1;
            }
        });
    return built.at(::foundation::core::index<0>());
}
