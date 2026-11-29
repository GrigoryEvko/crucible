// A borrow of a word lends the object to a body for the time of one call.  A
// body that gives a reference to the object would keep the object past the
// call, so a claim of the word after the call would end the object that the
// reference names.

#include <foundation/core/Ref.h>

class Table {
public:
    static int keep(::foundation::core::BoxWord<int, Table> word) {
        ::foundation::core::box_word_key<Table> const key{};
        int& kept = word.borrow(key, [](int& object) noexcept -> int& { return object; });
        return kept;
    }
};

int main() { return Table::keep(::foundation::core::BoxWord<int, Table>{}); }
