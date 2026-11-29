// A borrow of a word lends the object to a body for the time of one call.  A
// body that captures by reference a place of its caller that holds a borrow
// can keep a view of the object past the call, so a claim of the word after
// the call would end the object that the view names.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

class Table {
public:
    static int keep(::foundation::core::BoxWord<int, Table> word) {
        ::foundation::core::box_word_key<Table> const key{};
        ::foundation::core::Option<::foundation::core::View<int const>> kept{::foundation::core::none};
        return word.borrow(key, [&kept](int& object) noexcept { return kept.is_some() ? 0 : object; });
    }
};

int main() { return Table::keep(::foundation::core::BoxWord<int, Table>{}); }
