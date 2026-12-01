// An admission decision crosses a runtime boundary only as a declared
// decision, and only a controller of admissions makes one.  A raw decision
// does not convert.

#include <crucible/cntp/Backpressure.h>

int main() {
    namespace cntp = crucible::cntp;
    cntp::AdmissionDecision const raw{.socket = cntp::SocketIdentity{3u}};
    cntp::DeclaredAdmissionDecision declared = raw;
    return static_cast<int>(declared.value().retry_after_ms);
}
