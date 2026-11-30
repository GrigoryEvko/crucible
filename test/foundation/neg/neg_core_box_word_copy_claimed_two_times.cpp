// A word names its object alone.  A copy of a word would be a second name of
// the object, and a claim of each name would free the object two times.  So
// a word has no copy.

#include <foundation/core/Ref.h>

#include <utility>

class Table {
public:
    static int claim_word_and_copy(::foundation::core::BoxWord<int, Table> word) {
        ::foundation::core::box_word_key<Table> const key{};
        ::foundation::core::BoxWord<int, Table> copy = word;
        ::foundation::core::Box<int> const first = ::foundation::core::claim_box(std::move(word), key);
        ::foundation::core::Box<int> const second = ::foundation::core::claim_box(std::move(copy), key);
        return *first + *second;
    }
};

int main() { return Table::claim_word_and_copy(::foundation::core::BoxWord<int, Table>{}); }
