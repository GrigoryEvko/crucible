#include <crucible/cntp/MtlsTransport.h>

// The key of the tag of mTLS has a private constructor, and its one friend is
// the door of the three mints of the family.  A file that writes the key at
// the keyed retag does not compile, so no file tags a fingerprint, a config or
// a peer that no mint checked.

int main() {
    namespace cntp = crucible::cntp;

    cntp::MtlsCertificateFingerprint const fingerprint = ::fixy::retag<cntp::declared::Mtls>(
        ::fixy::mint_tagged<::fixy::tags::source::Mtls>(cntp::MtlsSha256Fingerprint{}), cntp::detail::MtlsKey{});
    (void)fingerprint;
    return 0;
}
