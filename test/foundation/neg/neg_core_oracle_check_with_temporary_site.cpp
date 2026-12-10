// A check of an oracle takes no Site that its call builds.  A constant
// evaluation of the caller builds such a Site at each call, and the
// constructor of Site walks its two names, so a loop of reads would cross the
// limit of the operations of the evaluation.

#include <foundation/core/Oracle.h>

int main() {
    CRUCIBLE_ORACLE_AT(::foundation::core::OracleKind::forged_tag, ::foundation::core::Site{}, true);
    return 0;
}
