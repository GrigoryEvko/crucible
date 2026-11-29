// A borrow of a word lends the object to a body for the time of one call.  A
// body that claims the word that it borrows would end the object while it
// holds the reference.  The door carries the annotation borrow_match, so the
// rule borrow-match refuses the move of the word in the body.

#include <foundation/core/Ref.h>

#include <utility>

class Table {
public:
    static int claim_in_body(::foundation::core::BoxWord<int, Table> word) {
        ::foundation::core::box_word_key<Table> const key{};
        return word.borrow(key, [&word, &key](int& object) noexcept {
            ::foundation::core::Box<int> const claimed = ::foundation::core::claim_box(std::move(word), key);
            static_cast<void>(claimed);
            return object;
        });
    }
};

int main() { return Table::claim_in_body(::foundation::core::BoxWord<int, Table>{}); }
