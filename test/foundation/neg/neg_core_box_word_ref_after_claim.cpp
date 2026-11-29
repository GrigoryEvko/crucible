// A borrow of a word lends the object to a body for the time of one call.  A
// borrow with no body would give a Ref out of the call, and a claim of the
// word after the call would end the object that the Ref names, so a read
// through the Ref would read freed storage.

#include <foundation/core/Ref.h>

#include <utility>

class Table {
public:
    static int read_after_claim(::foundation::core::BoxWord<int, Table> word) {
        ::foundation::core::box_word_key<Table> const key{};
        auto const ref = word.borrow(key);
        {
            ::foundation::core::Box<int> const claimed = ::foundation::core::claim_box(std::move(word), key);
            static_cast<void>(claimed);
        }
        return *ref;
    }
};

int main() { return Table::read_after_claim(::foundation::core::BoxWord<int, Table>{}); }
