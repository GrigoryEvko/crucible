#include <crucible/cntp/Tcam.h>

// A rule under the public source tag is not a declared rule.  The tag of a
// declared rule is keyed, so only declare_tcam_rule gives one, and a copy of
// the old mint_tagged call does not compile.  The rule of the copy matches a
// prefix of 40 bits, which the check of the rule refuses.

int main() {
    namespace tcam = crucible::cntp::tcam;

    tcam::TcamFlowRule raw{};
    raw.match.src_prefix_bits = 40;
    tcam::DeclaredTcamFlowRule const rule = ::fixy::mint_tagged<::fixy::tags::source::TcamFlowRule>(raw);
    (void)rule;
    return 0;
}
