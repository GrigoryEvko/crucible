// The unchecked borrow of a box cell takes the key of a grant of the hatch
// beside the key of the authority.  A member of the authority that holds no
// grant calls the hatch with the key of the authority alone, and the call does
// not compile.

#include <foundation/core/Ref.h>

struct Table {
    static void read(::foundation::core::BoxCell<int, Table> const& cell) noexcept {
        (void)cell.borrow_unchecked(::foundation::core::box_word_key<Table>{});
    }
};

int main() { return 0; }
