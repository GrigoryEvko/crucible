#include <crucible/cntp/Tcam.h>

// The key of a declared rule has a private constructor, and its one friend is
// the door of declare_tcam_rule.  A file that writes the key at the keyed
// retag does not compile, so no file declares a rule that the check did not
// read.

int main() {
    namespace tcam = crucible::cntp::tcam;

    tcam::TcamFlowRule raw{};
    raw.match.src_prefix_bits = 40;
    tcam::DeclaredTcamFlowRule const rule = ::fixy::retag<tcam::declared::TcamRule>(
        ::fixy::mint_tagged<::fixy::tags::source::TcamFlowRule>(raw), tcam::detail::TcamRuleKey{});
    (void)rule;
    return 0;
}
