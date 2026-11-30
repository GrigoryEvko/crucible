// Negative-compile test. This file must fail to compile.
//
// The name of an entry is a C text that borrows the characters that the entry
// owns.  A temporary entry frees them at the end of the full expression, so
// the name would dangle.  name_of refuses a temporary entry.

#include <crucible/SchemaTable.h>

int main() {
    auto const name = crucible::SchemaTable::name_of(crucible::SchemaEntry{});
    static_cast<void>(name);
    return 0;
}
