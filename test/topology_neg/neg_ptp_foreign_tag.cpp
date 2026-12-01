#include <crucible/topology/Ptp.h>

// A status under the public source tag is not a status of a daemon report.
// The tag of a declared status is keyed, so only ptp_status_from_daemon_report
// gives one, and a copy of the old mint_tagged call does not compile.  The
// status of the copy is synchronized with no report, and its offset is past
// each bound that a report admits.

int main() {
    namespace topology = crucible::topology;

    topology::DeclaredPtpStatus const status = ::fixy::mint_tagged<::fixy::tags::source::Ptp>(topology::PtpStatus{
        .servo = topology::PtpServoState::Slave,
        .offset_from_master_ns = 1000000000,
    });
    (void)status;
    return 0;
}
