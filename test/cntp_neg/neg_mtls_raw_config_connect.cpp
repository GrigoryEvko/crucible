#include <crucible/cntp/MtlsTransport.h>

// connect_mtls requires a DeclaredMtlsConfig under the keyed tag of mTLS.  A
// raw config cannot drive the transport identity of a federation peer.
// Every other argument comes from its door, so the tag is the only refusal.

// The connect path is a stub, and its deprecation is not the error under
// test.
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"

int main() {
    using namespace crucible::cntp;
    MtlsConfig raw{
        .ca_cert = ::fixy::mint_linear<MtlsCertificateBytes>(),
        .client_cert = ::fixy::mint_linear<MtlsCertificateBytes>(),
        .client_key = ::fixy::mint_secret<MtlsPrivateKeyBytes>(),
        .policy = {},
    };
    SocketFd fd{};
    auto dns = MtlsDnsName::from("peer.example.org").expect("the name is a DNS name");
    MtlsSha256Fingerprint pin{};
    pin.bytes.fill(std::byte{0x55});
    auto fp = admit_certificate_fingerprint(pin).expect("the fingerprint has a byte that is not zero");
    auto result = connect_mtls(fd, raw, dns, fp);
    (void)result;
    return 0;
}
