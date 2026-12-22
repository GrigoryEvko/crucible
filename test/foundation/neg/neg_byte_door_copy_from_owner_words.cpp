// A copy of an array of cells into another array.  Each cell holds the word of a
// Box, so it owns the object of the word.  Two cells of one word would give two
// Boxes of one object, and the second one would end an object that has ended.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>

class Authority final {};
using Cell = ::foundation::core::BoxCell<int, Authority>;

inline void copy_cells(::foundation::core::FixedArray<Cell, 4>& target,
                       ::foundation::core::FixedArray<Cell, 4> const& source) {
    target.copy_from(source.view());
}

int main() {}
