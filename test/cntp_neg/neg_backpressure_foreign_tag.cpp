#include <crucible/cntp/Backpressure.h>

// A decision under the public source tag is not a declared decision.  The tag
// of a declared decision is keyed, so only a controller of admissions gives
// one, and a copy of the old mint_tagged call does not compile.

int main() {
    namespace cntp = crucible::cntp;

    cntp::DeclaredAdmissionDecision const decision = ::fixy::mint_tagged<::fixy::tags::source::AdmissionDecision>(
        cntp::AdmissionDecision{.socket = cntp::SocketIdentity{3u}});
    (void)decision;
    return 0;
}
