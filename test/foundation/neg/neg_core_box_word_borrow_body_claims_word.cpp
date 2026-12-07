// A borrow of a word lends the object to a body for the time of one call.  A
// body that claims the word that it borrows would end the object while it
// holds the reference.  The word is linear, and the body captures it by a
// reference that is not const, so the body gate of the door
// (HoldsNoLinearValue of foundation/Linear.h) refuses the call at compile
// time.  The kinds two-names and borrow-match of the plugin read the same
// call, but the refused call builds no body for them.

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
