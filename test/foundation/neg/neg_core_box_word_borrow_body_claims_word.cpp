// A borrow of a word lends the object to a body for the time of one call.  A
// body that claims the word that it borrows would end the object while it
// holds the reference.  Two rules refuse the one call below.  The word is
// linear, so the kind two-names of the rule view-escape refuses the call,
// which gives the word to the door and to a capture of the body.  The door
// carries the annotation borrow_match, so the rule borrow-match refuses the
// move of the word in the body.

#include <foundation/core/Ref.h>

#include <utility>

using ::foundation::core::claim_box;

class Table {
public:
    static int claim_in_body(::foundation::core::BoxWord<int, Table> word) {
        ::foundation::core::box_word_key<Table> const key{};
        return word.borrow(key, [&word, &key](int&) noexcept { return claim_box(std::move(word), key).consume(); });
    }
};

int main() { return Table::claim_in_body(::foundation::core::BoxWord<int, Table>{}); }
