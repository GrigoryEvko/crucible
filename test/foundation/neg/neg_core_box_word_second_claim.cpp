// A claim takes the word that the authority gives up and leaves it empty.  A
// claim of a named word with no move would leave the word full, so a second
// claim of the same name would end the object of the first Box again.

#include <foundation/core/Ref.h>

#include <utility>

class Table {
public:
    static int claim_two_times(::foundation::core::BoxWord<int, Table> word) {
        ::foundation::core::box_word_key<Table> const key{};
        ::foundation::core::Box<int> const first = ::foundation::core::claim_box(std::move(word), key);
        ::foundation::core::Box<int> const second = ::foundation::core::claim_box(word, key);
        return *first + *second;
    }
};

int main() { return Table::claim_two_times(::foundation::core::BoxWord<int, Table>{}); }
