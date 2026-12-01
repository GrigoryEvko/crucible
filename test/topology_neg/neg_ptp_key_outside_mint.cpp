#include <crucible/topology/Ptp.h>

// The key of the tag of a status and a diagnostic has a private constructor,
// and its one friend is the door of the two derivations of a daemon report.
// A file that writes the key at the keyed retag does not compile, so no file
// tags a status or a diagnostic that no report gave.

int main() {
    namespace topology = crucible::topology;

    topology::DeclaredPtpStatus const status = ::fixy::retag<topology::declared::Ptp>(
        ::fixy::mint_tagged<::fixy::tags::source::Ptp>(topology::PtpStatus{.servo = topology::PtpServoState::Slave}),
        topology::detail::PtpKey{});
    (void)status;
    return 0;
}
