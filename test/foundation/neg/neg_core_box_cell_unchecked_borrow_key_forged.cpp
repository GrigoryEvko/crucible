// The key of the unchecked borrow of a box cell has a private constructor, and
// only a grant of the hatch makes one.  A member of the authority that builds
// the key itself does not compile.

#include <foundation/core/Ref.h>

struct Table {
    static void read(::foundation::core::BoxCell<int, Table> const& cell) noexcept {
        (void)cell.borrow_unchecked(::foundation::core::box_word_key<Table>{},
                                    ::foundation::core::BoxCellUncheckedBorrowKey{});
    }
};

int main() { return 0; }
