// A check of an oracle cell takes no Site that its call builds.  A constant
// evaluation of the owner builds such a Site at each call, and the
// constructor of Site walks its two names, so a loop of reads would cross the
// limit of the operations of the evaluation.

#include <foundation/core/Oracle.h>

int main() {
    ::foundation::core::OracleCell<bool> const mark{true};
    mark.require([](bool is_spent) noexcept { return is_spent; }, ::foundation::core::OracleKind::owed_alternative_end,
                 ::foundation::core::Site{});
    return 0;
}
