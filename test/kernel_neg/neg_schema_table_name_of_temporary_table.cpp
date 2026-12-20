// Negative-compile test. This file must fail to compile.
//
// The name of an entry is a C text that points into the pool of its table.
// A temporary table ends at the end of the full expression, so the name would
// dangle.  name_of refuses a temporary table.

#include <crucible/SchemaTable.h>

int main() {
    auto const name = crucible::SchemaTable{}.name_of(crucible::SchemaEntry{});
    static_cast<void>(name);
    return 0;
}
