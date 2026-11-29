// A check of an oracle takes no Site that its call builds.  A constant
// evaluation of the caller builds such a Site at each call, and the
// constructor of Site walks its two names, so a loop of reads would cross the
// limit of the operations of the evaluation.

#include <foundation/core/Oracle.h>

int main() {
    ::foundation::core::require_oracle([] noexcept { return true; }, ::foundation::core::OracleKind::forged_tag,
                                       ::foundation::core::Site{});
    return 0;
}
