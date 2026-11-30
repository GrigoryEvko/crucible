// A body of a borrow that holds a copy of the word that it borrows could
// claim the copy while the door lends the object.  The read of the object
// after the claim would then read freed storage, and the claim of the word
// after the borrow would free the object again.  A word has no copy, so no
// body holds one.

#include <foundation/core/Ref.h>

#include <utility>

class Table {
public:
    static int claim_copy_in_body(::foundation::core::BoxWord<int, Table> word) {
        ::foundation::core::box_word_key<Table> const key{};
        int const read = word.borrow(key, [copy = word, &key](int& object) mutable noexcept {
            ::foundation::core::Box<int> const claimed = ::foundation::core::claim_box(std::move(copy), key);
            static_cast<void>(claimed);
            return object;
        });
        ::foundation::core::Box<int> const last = ::foundation::core::claim_box(std::move(word), key);
        return read + *last;
    }
};

int main() { return Table::claim_copy_in_body(::foundation::core::BoxWord<int, Table>{}); }
