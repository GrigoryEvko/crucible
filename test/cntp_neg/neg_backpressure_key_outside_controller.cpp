#include <crucible/cntp/Backpressure.h>

// The key of a declared decision has a private constructor, and its one
// friend is the controller of admissions.  A file that writes the key at the
// keyed retag does not compile, so no file declares a decision that no
// controller made.

int main() {
    namespace cntp = crucible::cntp;

    cntp::DeclaredAdmissionDecision const decision =
        ::fixy::retag<cntp::declared::Admission>(::fixy::mint_tagged<::fixy::tags::source::AdmissionDecision>(
                                                     cntp::AdmissionDecision{.socket = cntp::SocketIdentity{3u}}),
                                                 cntp::detail::AdmissionKey{});
    (void)decision;
    return 0;
}
