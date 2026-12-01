#include <crucible/cntp/MtlsTransport.h>

// A fingerprint under the public source tag is not a checked fingerprint.
// The tag of mTLS is keyed, so only admit_certificate_fingerprint gives one,
// and a copy of the old mint_tagged call does not compile.  The fingerprint of
// the copy has zero bytes only, which the admission refuses.

int main() {
    namespace cntp = crucible::cntp;

    cntp::MtlsCertificateFingerprint const fingerprint =
        ::fixy::mint_tagged<::fixy::tags::source::Mtls>(cntp::MtlsSha256Fingerprint{});
    (void)fingerprint;
    return 0;
}
