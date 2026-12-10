// Negative-compile test. This file must fail to compile.
//
// The test door of a Sanitized name plants a name that no check read, so it
// takes a context that owns Test.  A call with no context does not compile.

#include <crucible/SchemaTable.h>

int main() {
    const crucible::SanitizedSchemaName planted =
        crucible::mint_planted_schema_name(crucible::SchemaHash{0x42}, ::fixy::TextView{"aten::mm"});
    return planted.parts().full_size() == 8 ? 0 : 1;
}
