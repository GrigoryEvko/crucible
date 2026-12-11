// fixy/Federation.h: the federation door admits a peer only through a
// handshake that verifies under the shared key, once for each nonce.
//
// The organizations are classes at namespace scope with external
// linkage, because the reflection hash that names an organization on
// the wire refuses a class with internal linkage.

#include <fixy/Federation.h>

#include <fixy/Core.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

struct[[= ::foundation::reflect::stable_number{1}]] FederationTestOrg {};
struct[[= ::foundation::reflect::stable_number{2}]] FederationOtherOrg {};

// The same organization as FederationTestOrg under another name in another
// namespace: its org id reads the number and no name, so it keeps the id.
namespace moved_org {
struct[[= ::foundation::reflect::stable_number{1}]] RenamedTestOrg {};
}  // namespace moved_org
struct FederationStatefulOrg {
    int id = 0;
};

namespace {

namespace eff = ::foundation::effects;
namespace fp = ::foundation::permissions;
namespace fed = ::fixy::federation;
using ::fixy::mint_secret;
using ::fixy::Secret;
using ::foundation::core::SipKeyBytes;

using IoCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO>>;
using Admission = fp::FederationAdmission<FederationTestOrg>;
using TestPolicy = fed::policy::admit_orgs<FederationTestOrg>;

[[nodiscard]] constexpr SipKeyBytes test_key(std::uint8_t first) noexcept {
    SipKeyBytes const key = ::fixy::build_fixed_array<std::byte, SipKeyBytes::size()>([first](auto run) noexcept {
        std::uint8_t next = first;
        for (std::byte& byte : run) {
            byte = static_cast<std::byte>(next);
            ++next;
        }
    });
    return key;
}

// ── Compile-time cells ──────────────────────────────────────────────

static_assert(fed::federation_org_id<FederationTestOrg>.is_set());
static_assert(fed::federation_org_id<FederationTestOrg> != fed::federation_org_id<FederationOtherOrg>);
static_assert(fed::federation_org_id<FederationTestOrg> == fed::federation_org_id<moved_org::RenamedTestOrg>,
              "a rename of the class of an organization keeps its org id");
static_assert(fed::policy_admits(^^TestPolicy, ^^FederationTestOrg));
static_assert(!fed::policy_admits(^^TestPolicy, ^^FederationOtherOrg));

// A class of the caller is no policy, whatever members it declares, and an
// organization reached through an alias is the organization itself.
struct AdmitsEveryOrg {
    template <class Org>
    static constexpr bool admits = true;
};
using TestOrgAlias = FederationTestOrg;
static_assert(!fed::policy_admits(^^AdmitsEveryOrg, ^^FederationTestOrg));
static_assert(fed::policy_admits(^^TestPolicy, ^^TestOrgAlias));
static_assert(fed::policy_admits(^^fed::policy::admit_orgs<FederationOtherOrg, FederationTestOrg>,
                                 ^^FederationTestOrg));

// An organization is an empty class.  The door that signs a handshake,
// and the identity on the wire, refuse a type that is not a class and a
// class that holds state.
template <typename Org>
concept SignsHandshakeFor = requires(Secret<SipKeyBytes>&& key) {
    fed::sign_handshake<Org>(std::move(key), fed::PeerKeyFingerprint{1}, fed::Nonce{1});
};
template <typename Org>
concept HasOrgId = requires { fed::federation_org_id<Org>; };
static_assert(SignsHandshakeFor<FederationTestOrg> && HasOrgId<FederationTestOrg>);
static_assert(!SignsHandshakeFor<int> && !HasOrgId<int>);
static_assert(!SignsHandshakeFor<FederationStatefulOrg> && !HasOrgId<FederationStatefulOrg>);

// The message is the domain word and the three fields, little-endian.
inline constexpr fed::HandshakeMessage kSampleMessage =
    fed::handshake_message(fed::OrgId{1}, fed::PeerKeyFingerprint{2}, fed::Nonce{3});
static_assert(kSampleMessage.at(::foundation::core::index<0>()) == std::byte{'c'});
static_assert(kSampleMessage.at(::foundation::core::index<7>()) == std::byte{'1'});
static_assert(kSampleMessage.at(::foundation::core::index<8>()) == std::byte{1});
static_assert(kSampleMessage.at(::foundation::core::index<16>()) == std::byte{2});
static_assert(kSampleMessage.at(::foundation::core::index<24>()) == std::byte{3});

// Each field is a type of its own.  No word converts into another word or
// comes from a raw integer, so a call that swaps two fields names no
// candidate.  <cstdint> brings std::uint64_t in with a using-declaration,
// which ^^ does not reflect, so an alias names the raw word.
using raw_word = std::uint64_t;

[[nodiscard]] consteval bool words_stay_apart() {
    const std::array words{std::meta::dealias(^^fed::OrgId), std::meta::dealias(^^fed::PeerKeyFingerprint),
                           std::meta::dealias(^^fed::Nonce), std::meta::dealias(^^fed::HandshakeMac)};
    for (const std::meta::info held : words) {
        if (std::meta::is_convertible_type(^^raw_word, held)) return false;
        for (const std::meta::info other : words) {
            if (std::meta::is_convertible_type(held, other) != (held == other)) return false;
        }
    }
    return true;
}
static_assert(words_stay_apart());

template <typename... Fields>
inline constexpr bool handshake_takes = std::is_invocable_v<decltype(&fed::handshake_message), Fields...>;
static_assert(handshake_takes<fed::OrgId, fed::PeerKeyFingerprint, fed::Nonce>);
static_assert(!handshake_takes<fed::PeerKeyFingerprint, fed::OrgId, fed::Nonce>
              && !handshake_takes<fed::OrgId, fed::Nonce, fed::PeerKeyFingerprint>
              && !handshake_takes<std::uint64_t, std::uint64_t, std::uint64_t>);

// The MAC word and the tag are the same eight bytes.
static_assert(fed::mac_of(fed::tag_of(fed::HandshakeMac{0x0123456789abcdefULL})).raw() == 0x0123456789abcdefULL);

// The admission is one object in one place: no copy and no move.
static_assert(!std::is_copy_constructible_v<Admission> && !std::is_move_constructible_v<Admission>);
static_assert(!std::is_default_constructible_v<Admission>);

// A foreground context cannot open the door; a context whose row holds
// IO can.
static_assert(fed::CtxFitsFederationAdmission<IoCtx, FederationTestOrg, TestPolicy>);
static_assert(!fed::CtxFitsFederationAdmission<eff::Ctx<eff::ctx_cap::Fg, eff::Row<>>, FederationTestOrg, TestPolicy>);
static_assert(!fed::CtxFitsFederationAdmission<IoCtx, FederationOtherOrg, TestPolicy>);

// ── The replay window ───────────────────────────────────────────────

// Records a nonce that the window admits as fresh.
constexpr void record_fresh(fed::ReplayWindow& window, fed::Nonce nonce) noexcept {
    window.record(window.admit(nonce).expect("the window admits the nonce as fresh"));
}

// A nonce that the window does not admit gives the verdict that refuses it.
[[nodiscard]] constexpr bool window_admits_only_a_fresh_nonce() noexcept {
    fed::ReplayWindow window{};
    record_fresh(window, fed::Nonce{5});
    bool const is_replay_refused =
        window.admit(fed::Nonce{5})
            .match([](fed::FreshNonce) noexcept { return false; },
                   [](fed::NonceVerdict refused) noexcept { return refused == fed::NonceVerdict::Replayed; });
    bool const is_missing_refused =
        window.admit(fed::Nonce{0})
            .match([](fed::FreshNonce) noexcept { return false; },
                   [](fed::NonceVerdict refused) noexcept { return refused == fed::NonceVerdict::Missing; });
    return is_replay_refused && is_missing_refused;
}
static_assert(window_admits_only_a_fresh_nonce());

[[nodiscard]] constexpr bool window_follows_its_eviction_rule() noexcept {
    fed::ReplayWindow window{};
    if (window.verdict(fed::Nonce{0}) != fed::NonceVerdict::Missing) return false;
    if (window.verdict(fed::Nonce{5}) != fed::NonceVerdict::Fresh) return false;
    record_fresh(window, fed::Nonce{5});
    if (window.verdict(fed::Nonce{5}) != fed::NonceVerdict::Replayed) return false;
    // A nonce below the highest and inside the window is fresh once.
    if (window.verdict(fed::Nonce{3}) != fed::NonceVerdict::Fresh) return false;
    record_fresh(window, fed::Nonce{3});
    if (window.verdict(fed::Nonce{3}) != fed::NonceVerdict::Replayed) return false;
    // A move up by less than the width keeps the record of 3 and of 5.
    record_fresh(window, fed::Nonce{60});
    if (window.verdict(fed::Nonce{5}) != fed::NonceVerdict::Replayed) return false;
    if (window.verdict(fed::Nonce{3}) != fed::NonceVerdict::Replayed) return false;
    if (window.verdict(fed::Nonce{4}) != fed::NonceVerdict::Fresh) return false;
    // At an offset of 64 the nonce is out of the window and too old.
    record_fresh(window, fed::Nonce{67});
    if (window.verdict(fed::Nonce{3}) != fed::NonceVerdict::TooOld) return false;
    if (window.verdict(fed::Nonce{4}) != fed::NonceVerdict::Fresh) return false;
    if (window.verdict(fed::Nonce{5}) != fed::NonceVerdict::Replayed) return false;
    // A jump of the full width or more forgets everything below.
    record_fresh(window, fed::Nonce{1000});
    if (window.verdict(fed::Nonce{67}) != fed::NonceVerdict::TooOld) return false;
    if (window.verdict(fed::Nonce{1000}) != fed::NonceVerdict::Replayed) return false;
    if (window.verdict(fed::Nonce{999}) != fed::NonceVerdict::Fresh) return false;
    return window.verdict(fed::Nonce{1000 - 63}) == fed::NonceVerdict::Fresh
        && window.verdict(fed::Nonce{1000 - 64}) == fed::NonceVerdict::TooOld;
}
static_assert(window_follows_its_eviction_rule());

// ── Runtime cells ───────────────────────────────────────────────────

struct Fixture {
    IoCtx ctx{eff::testing::bg()};
};

[[nodiscard]] Admission open_test_admission(Fixture const& fixture) noexcept {
    return Admission::mint_federation_admission<TestPolicy>(fixture.ctx, mint_secret<SipKeyBytes>(test_key(1)));
}

// One admittance.  The token of the local cipher goes in, and it comes
// back into the same variable with the same brand on each path.
template <typename LocalCipher>
[[nodiscard]] auto admit(Admission& admission, LocalCipher& local_cipher,
                         fed::FederationHandshake const& handshake) noexcept {
    auto [returned_cipher, admitted] = admission.mint_federation_admittance(std::move(local_cipher), handshake);
    static_assert(std::is_same_v<decltype(returned_cipher), LocalCipher>);
    local_cipher = std::move(returned_cipher);
    return std::move(admitted);
}

// The type of the value of a Result, for a check in an unevaluated operand.
// The function has no definition, so no call can run.
template <typename Value, typename Error>
Value value_type_of(fixy::Result<Value, Error> const& result) noexcept;

// True when the admittance refused the handshake for the reason.  The Result
// of an admittance holds a linear peer token, so the check takes the Result,
// and a token that it finds ends at the drop door.
template <typename Admitted>
[[nodiscard]] bool refused_with(Admitted admitted, fed::AdmittanceError reason) noexcept {
    return std::move(admitted).match(
        [](auto token) noexcept {
            ::foundation::linear::drop(std::move(token));
            return false;
        },
        [reason](fed::AdmittanceError error) noexcept { return error == reason; });
}

// True when the admittance admitted the peer.  The peer token ends at the drop
// door.
template <typename Admitted>
[[nodiscard]] bool was_admitted(Admitted admitted) noexcept {
    return std::move(admitted).match(
        [](auto token) noexcept {
            ::foundation::linear::drop(std::move(token));
            return true;
        },
        [](fed::AdmittanceError) noexcept { return false; });
}

// A handshake that the peer tags under the shared key admits the peer,
// and the same handshake a second time is a replay.
int check_admits_once() {
    Fixture fixture;
    Admission admission = open_test_admission(fixture);
    auto local_cipher = fp::mint_permission_root<fed::LocalCipherTag>(fixture.ctx);
    auto [peer_key, handshake] = fed::sign_handshake<FederationTestOrg>(mint_secret<SipKeyBytes>(test_key(1)),
                                                                        fed::PeerKeyFingerprint{42}, fed::Nonce{1});
    auto admitted = admit(admission, local_cipher, handshake);
    static_assert(std::is_same_v<typename decltype(value_type_of(admitted))::tag_type,
                                 fp::tag::FederatedPeer<FederationTestOrg>>);
    if (!was_admitted(std::move(admitted))) return 10;
    auto replayed = admit(admission, local_cipher, handshake);
    if (!refused_with(std::move(replayed), fed::AdmittanceError::Replayed)) return 11;

    auto [kept, second] =
        fed::sign_handshake<FederationTestOrg>(std::move(peer_key), fed::PeerKeyFingerprint{42}, fed::Nonce{2});
    if (!was_admitted(admit(admission, local_cipher, second))) return 12;
    return 0;
}

// Each refusal names its reason, and a refused handshake moves nothing:
// the honest handshake with the same nonce is admitted afterwards.
int check_each_refusal() {
    Fixture fixture;
    Admission admission = open_test_admission(fixture);
    auto local_cipher = fp::mint_permission_root<fed::LocalCipherTag>(fixture.ctx);
    auto [peer_key, honest] = fed::sign_handshake<FederationTestOrg>(mint_secret<SipKeyBytes>(test_key(1)),
                                                                     fed::PeerKeyFingerprint{42}, fed::Nonce{9});

    fed::FederationHandshake wrong_org = honest;
    wrong_org.org_id = fed::federation_org_id<FederationOtherOrg>;
    auto refused_org = admit(admission, local_cipher, wrong_org);
    if (!refused_with(std::move(refused_org), fed::AdmittanceError::OrgMismatch)) return 20;

    fed::FederationHandshake no_peer_key = honest;
    no_peer_key.peer_key_fingerprint = fed::PeerKeyFingerprint{};
    auto refused_peer_key = admit(admission, local_cipher, no_peer_key);
    if (!refused_with(std::move(refused_peer_key), fed::AdmittanceError::MissingPeerKey)) return 21;

    fed::FederationHandshake no_nonce = honest;
    no_nonce.nonce = fed::Nonce{};
    auto refused_nonce = admit(admission, local_cipher, no_nonce);
    if (!refused_with(std::move(refused_nonce), fed::AdmittanceError::MissingNonce)) return 22;

    // A changed field breaks the tag, and so does a changed tag.
    fed::FederationHandshake other_peer_key = honest;
    other_peer_key.peer_key_fingerprint = fed::PeerKeyFingerprint{43};
    auto refused_field = admit(admission, local_cipher, other_peer_key);
    if (!refused_with(std::move(refused_field), fed::AdmittanceError::BadMac)) return 23;

    fed::FederationHandshake forged_mac = honest;
    forged_mac.mac = fed::HandshakeMac{honest.mac.raw() ^ 1U};
    auto refused_mac = admit(admission, local_cipher, forged_mac);
    if (!refused_with(std::move(refused_mac), fed::AdmittanceError::BadMac)) return 24;

    // A forged handshake with a nonce far above the window does not move
    // the window, so it cannot push out the nonce of the honest one.
    fed::FederationHandshake far_forgery = honest;
    far_forgery.nonce = fed::Nonce{honest.nonce.raw() + 1000};
    auto refused_far = admit(admission, local_cipher, far_forgery);
    if (!refused_with(std::move(refused_far), fed::AdmittanceError::BadMac)) return 25;

    if (!was_admitted(admit(admission, local_cipher, honest))) return 26;
    return 0;
}

// A handshake tagged under another key does not verify.
int check_other_key() {
    Fixture fixture;
    Admission admission = open_test_admission(fixture);
    auto local_cipher = fp::mint_permission_root<fed::LocalCipherTag>(fixture.ctx);
    auto [stranger_key, handshake] = fed::sign_handshake<FederationTestOrg>(mint_secret<SipKeyBytes>(test_key(2)),
                                                                            fed::PeerKeyFingerprint{42}, fed::Nonce{1});
    auto refused = admit(admission, local_cipher, handshake);
    if (!refused_with(std::move(refused), fed::AdmittanceError::BadMac)) return 30;
    return 0;
}

// A nonce more than 63 below the highest accepted one is refused as too
// old, even though the admission never saw it.
int check_too_old() {
    Fixture fixture;
    Admission admission = open_test_admission(fixture);
    auto local_cipher = fp::mint_permission_root<fed::LocalCipherTag>(fixture.ctx);
    auto [peer_key, late] = fed::sign_handshake<FederationTestOrg>(mint_secret<SipKeyBytes>(test_key(1)),
                                                                   fed::PeerKeyFingerprint{42}, fed::Nonce{100});
    if (!was_admitted(admit(admission, local_cipher, late))) return 40;
    auto [kept, early] =
        fed::sign_handshake<FederationTestOrg>(std::move(peer_key), fed::PeerKeyFingerprint{42}, fed::Nonce{36});
    auto refused = admit(admission, local_cipher, early);
    if (!refused_with(std::move(refused), fed::AdmittanceError::NonceTooOld)) return 41;
    return 0;
}

int check_error_names() {
    if (fed::admittance_error_name(fed::AdmittanceError::BadMac) != "BadMac") return 50;
    if (fed::admittance_error_name(fed::AdmittanceError::Replayed) != "Replayed") return 51;
    return 0;
}

}  // namespace

int main() {
    if (int rc = check_admits_once(); rc != 0) return rc;
    if (int rc = check_each_refusal(); rc != 0) return rc;
    if (int rc = check_other_key(); rc != 0) return rc;
    if (int rc = check_too_old(); rc != 0) return rc;
    if (int rc = check_error_names(); rc != 0) return rc;
    return 0;
}
