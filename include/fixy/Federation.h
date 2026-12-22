#pragma once

// The federation door.  A handshake that verifies under the key of the
// local organization is the one way to a token for a peer of another
// organization.
//
// The local organization holds a SipHash-2-4 key in a fixy::Secret.  A
// peer that holds the same key tags its handshake with it.  The
// admission below verifies that tag, refuses a nonce that it has seen
// or that is too old, and only then makes federation_admission_key, the
// key of the one constructor of Permission<tag::FederatedPeer<Org>>.
//
// foundation/permissions/Permission.h declares FederationAdmission and
// the key, and this header holds the definition of the admission.  The
// definition is the full door.  The rule home of the
// quarantine plugin refuses a definition, a specialization or a member
// definition of FederationAdmission in each other file
// (utils/tools/quarantine/home.cpp).

#include <fixy/Core.h>
#include <fixy/SipHash.h>
#include <fixy/Secret.h>
#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Pinned.h>
#include <foundation/contracts/Pre.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>
#include <foundation/reflect/NumberedId.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <string_view>
#include <type_traits>
#include <utility>

namespace fixy::federation {

// The local cipher.  Each admittance takes a token for it and gives the
// token back, so the holder of one token does one admittance at a time.
// Cipher state lives on disk and on remote storage, so the row is IO.
struct LocalCipherTag {
    using permission_row = ::foundation::effects::Row<::foundation::effects::Effect::IO>;
};

// An organization is named by an empty class.  Its identity on the wire
// is the numbered id of that class, so the class declares a stable_number
// (foundation/reflect/StableNumber.h), and a rename of the class or of its
// namespace keeps the identity.
template <typename Org>
concept FederationOrgTag = std::is_class_v<Org> && std::is_empty_v<Org>;

// The family of an org id: the class of an organization declares its number,
// below the block of a roster (roster_block_base of
// foundation/reflect/NumberedId.h), where the types of the base have theirs
// (fixy/FederatedNumbers.h).
inline constexpr ::foundation::reflect::numbered_family organization_family{
    .name = "a federation organization", .annotation_bound = ::foundation::reflect::roster_block_base};

namespace detail::handshake_word {

struct Org {};
struct PeerKeyFingerprint {};
struct Nonce {};
struct Mac {};

}  // namespace detail::handshake_word

// One 64-bit field of the handshake.  Each field is a type of its own,
// so a positional call cannot swap two of them.  Zero means that the
// sender did not set the field.
template <typename Kind>
class HandshakeWord {
public:
    constexpr HandshakeWord() noexcept = default;
    constexpr explicit HandshakeWord(std::uint64_t value) noexcept : value_{value} {}

    [[nodiscard]] constexpr std::uint64_t raw() const noexcept { return value_; }
    [[nodiscard]] constexpr bool is_set() const noexcept { return value_ != 0; }

    constexpr auto operator<=>(const HandshakeWord&) const noexcept = default;

private:
    std::uint64_t value_ = 0;
};

using OrgId = HandshakeWord<detail::handshake_word::Org>;
using PeerKeyFingerprint = HandshakeWord<detail::handshake_word::PeerKeyFingerprint>;
using Nonce = HandshakeWord<detail::handshake_word::Nonce>;
using HandshakeMac = HandshakeWord<detail::handshake_word::Mac>;

template <typename Org>
    requires FederationOrgTag<Org>
inline constexpr OrgId federation_org_id = OrgId{::foundation::reflect::numbered_id(^^Org, organization_family)};

namespace policy {

// The organizations that a deployment admits.  The admission mint
// refuses an organization that the policy does not name.  The policy
// holds no answer of its own: policy_admits reads the organizations from
// its template arguments.
template <typename... Orgs>
struct admit_orgs {};

}  // namespace policy

// True when policy reflects a specialization of admit_orgs that names
// org.  A class of the caller is no policy, whatever members it declares.
// The answer is a function at namespace scope that is not a template, so
// no translation unit can specialize it.  Complexity: linear in the
// organizations of the policy.
[[nodiscard]] consteval bool policy_admits(std::meta::info policy, std::meta::info org) {
    const std::meta::info type = std::meta::dealias(policy);
    if (!std::meta::has_template_arguments(type) || std::meta::template_of(type) != ^^policy::admit_orgs) return false;
    for (const std::meta::info named : std::meta::template_arguments_of(type)) {
        if (std::meta::dealias(named) == std::meta::dealias(org)) return true;
    }
    return false;
}

struct FederationHandshake {
    OrgId org_id{};
    PeerKeyFingerprint peer_key_fingerprint{};
    Nonce nonce{};
    HandshakeMac mac{};
};

enum class AdmittanceError : std::uint8_t {
    OrgMismatch = 1,
    MissingPeerKey = 2,
    MissingNonce = 3,
    Replayed = 4,
    NonceTooOld = 5,
    BadMac = 6,
};

[[nodiscard]] constexpr std::string_view admittance_error_name(AdmittanceError error) noexcept {
    switch (error) {
        case AdmittanceError::OrgMismatch:
            return "OrgMismatch";
        case AdmittanceError::MissingPeerKey:
            return "MissingPeerKey";
        case AdmittanceError::MissingNonce:
            return "MissingNonce";
        case AdmittanceError::Replayed:
            return "Replayed";
        case AdmittanceError::NonceTooOld:
            return "NonceTooOld";
        case AdmittanceError::BadMac:
            return "BadMac";
        default:
            return "<unknown AdmittanceError>";
    }
}

// ── The message that the tag authenticates ───────────────────────────
//
// A domain word, then the organization, the peer key and the nonce,
// each as eight little-endian bytes.  The domain word keeps a tag made
// for a handshake from verifying any other message under the same key.
// Its bytes read "crnfedv1".

inline constexpr std::uint64_t handshake_domain = 0x31766465666e7263ULL;
inline constexpr std::size_t handshake_message_bytes = 32;

using HandshakeMessage = ::foundation::core::FixedArray<std::byte, handshake_message_bytes>;

[[nodiscard]] constexpr HandshakeMessage handshake_message(OrgId org_id, PeerKeyFingerprint peer_key_fingerprint,
                                                           Nonce nonce) noexcept {
    ::foundation::core::FixedArray<std::uint64_t, 4> const words{handshake_domain, org_id.raw(),
                                                                 peer_key_fingerprint.raw(), nonce.raw()};
    return ::foundation::core::build_fixed_array<std::byte, HandshakeMessage::size()>([&words](auto run) noexcept {
        std::size_t at = 0;
        for (std::byte& byte : run) {
            std::uint64_t const word = words.at(::foundation::core::Index<4>::check(at / 8).expect("four words"));
            byte = static_cast<std::byte>(static_cast<std::uint8_t>(word >> (8 * (at % 8))));
            ++at;
        }
    });
}

// A tag and a MAC word are the same eight bytes, read little-endian.
[[nodiscard]] constexpr HandshakeMac mac_of(::foundation::core::SipTag const& tag) noexcept {
    std::uint64_t word = 0;
    int shift = 0;
    for (std::byte const byte : tag) {
        word |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(byte)) << shift;
        shift += 8;
    }
    return HandshakeMac{word};
}

[[nodiscard]] constexpr ::foundation::core::SipTag tag_of(HandshakeMac mac) noexcept {
    return ::foundation::core::build_fixed_array<std::byte, ::foundation::core::SipTag::size()>(
        [mac](auto run) noexcept {
            int shift = 0;
            for (std::byte& byte : run) {
                byte = static_cast<std::byte>(static_cast<std::uint8_t>(mac.raw() >> shift));
                shift += 8;
            }
        });
}

// The handshake of a peer of Org, tagged under the key that the peer
// shares with the local organization.  The key comes back beside it.  The
// moves of the Secret load the key into registers, and the door clears them
// before it returns, as the doors of fixy/SipHash.h do.
template <typename Org>
    requires FederationOrgTag<Org>
[[gnu::noinline, gnu::zero_call_used_regs("used")]]
[[nodiscard]] constexpr ::fixy::Record<Secret<::foundation::core::SipKeyBytes>, FederationHandshake>
sign_handshake(Secret<::foundation::core::SipKeyBytes>&& key, PeerKeyFingerprint peer_key_fingerprint,
               Nonce nonce) noexcept {
    OrgId const org_id = federation_org_id<Org>;
    HandshakeMessage const message = handshake_message(org_id, peer_key_fingerprint, nonce);
    auto [kept, tag] = siphash::sign(std::move(key), ::foundation::core::View<std::byte const>{message.view()});
    return {std::move(kept),
            FederationHandshake{
                .org_id = org_id, .peer_key_fingerprint = peer_key_fingerprint, .nonce = nonce, .mac = mac_of(tag)}};
}

// ── The seen-nonce store ─────────────────────────────────────────────
//
// The anti-replay window of IPsec (RFC 4303, section 3.4.3), over a
// 64-bit mask.  The window holds the highest nonce that it accepted and
// the 63 nonces below it.  Bit k of the mask is set when the nonce
// highest - k was accepted.
//
// Eviction rule: a nonce above the highest moves the window up to it,
// and each nonce that falls out of the bottom is forgotten.  The window
// refuses a nonce that it forgot, and every nonce more than 63 below
// the highest, as too old, because it can no longer tell whether it
// accepted that nonce.  So each peer takes its nonces from one
// increasing sequence, and a message that arrives more than 63 nonces
// late is refused.
//
// Zero is not a nonce: it means that the sender did not set the field.
//
// The store is 16 bytes, and each operation is O(1).

enum class NonceVerdict : std::uint8_t {
    Fresh,
    Missing,
    Replayed,
    TooOld,
};

class ReplayWindow;

// A nonce that the verdict of a window found fresh.  Only admit of a window
// builds one, so the window records no nonce that no verdict read.  It has a
// move and no copy, so one admit gives one record.
class [[nodiscard]] FreshNonce final {
public:
    FreshNonce(FreshNonce const&) = delete("a fresh nonce is recorded one time");
    FreshNonce& operator=(FreshNonce const&) = delete("a fresh nonce is recorded one time");
    constexpr FreshNonce(FreshNonce&&) noexcept = default;
    FreshNonce& operator=(FreshNonce&&) = delete("a fresh nonce names the one nonce of its admit");
    constexpr ~FreshNonce() = default;

    [[nodiscard]] constexpr Nonce nonce() const noexcept { return nonce_; }

private:
    constexpr explicit FreshNonce(Nonce nonce) noexcept : nonce_{nonce} {}

    friend class ReplayWindow;

    Nonce nonce_{};
    // No byte route builds a fresh nonce, so each one comes from admit.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

class ReplayWindow {
public:
    static constexpr std::uint64_t width = 64;

    [[nodiscard]] constexpr NonceVerdict verdict(Nonce nonce) const noexcept {
        if (!nonce.is_set()) return NonceVerdict::Missing;
        if (nonce.raw() > highest_) return NonceVerdict::Fresh;
        std::uint64_t const offset = highest_ - nonce.raw();
        if (offset >= width) return NonceVerdict::TooOld;
        return ((seen_ >> offset) & std::uint64_t{1}) != 0 ? NonceVerdict::Replayed : NonceVerdict::Fresh;
    }

    // The nonce as a fresh nonce, or the verdict that refuses it.
    [[nodiscard]] constexpr ::foundation::core::Result<FreshNonce, NonceVerdict> admit(Nonce nonce) const noexcept {
        NonceVerdict const found = verdict(nonce);
        if (found != NonceVerdict::Fresh) return ::foundation::core::err(found);
        return FreshNonce{nonce};
    }

    // Records one accepted nonce.  Call it only after the message that
    // carried the nonce verified, so that a forged message cannot move
    // the window and push out the nonces of honest ones.  The window can
    // record the same nonce through a second admit between the admit of
    // the token and this call, so the check of the verdict stays.
    constexpr void record(FreshNonce fresh) noexcept {
        Nonce const nonce = fresh.nonce();
        CRUCIBLE_PRE(verdict(nonce) == NonceVerdict::Fresh);
        if (nonce.raw() > highest_) {
            std::uint64_t const shift = nonce.raw() - highest_;
            seen_ = shift >= width ? std::uint64_t{1} : (seen_ << shift) | std::uint64_t{1};
            highest_ = nonce.raw();
            return;
        }
        seen_ |= std::uint64_t{1} << (highest_ - nonce.raw());
    }

private:
    std::uint64_t highest_ = 0;
    std::uint64_t seen_ = 0;
};

// The fit of the admission mint.  The context must admit the row of the
// local cipher and the row of the peer token, and the policy must be an
// admit_orgs that names the organization.
template <typename Ctx, typename Org, typename Policy>
concept CtxFitsFederationAdmission =
    ::foundation::effects::IsCtx<Ctx> && FederationOrgTag<Org>
    && ::foundation::permissions::CtxAdmitsPermission<LocalCipherTag, Ctx>
    && ::foundation::permissions::CtxAdmitsPermission<::foundation::permissions::tag::FederatedPeer<Org>, Ctx>
    && policy_admits(^^Policy, ^^Org);

// The peer token takes a fresh brand from each call site.  A caller
// cannot name the brand: an explicit template argument lands in this
// pack, and the pack must be empty.
template <typename... Explicit>
concept AdmittanceNamesNoBrand = sizeof...(Explicit) == 0;

}  // namespace fixy::federation

// The admission of peers of one organization.  It is Pinned, and one
// thread owns it: each admittance reads and writes the replay window.
//
// Every member that could reach the key is defined here, in the class
// body.  The guard refuses a definition of one elsewhere, and the
// language refuses a second definition in a file that includes this one.
// The copy and move members are implicit, because Pinned deletes them,
// and the language does not let a file specialize an implicit member.
template <typename Org>
class foundation::permissions::FederationAdmission final
    : ::foundation::Pinned<::foundation::permissions::FederationAdmission<Org>> {
    static_assert(::fixy::federation::FederationOrgTag<Org>,
                  "FederationAdmission<Org>: Org must be an empty class that names an organization.");

public:
    // The admission of Org, under a key that the local organization
    // shares with its peers of Org.  The admission holds no token of the
    // local cipher.  Each admittance takes one and gives it back.  The mint
    // clears the registers that held the key before it returns, as the doors
    // of fixy/SipHash.h do.
    template <typename Policy, typename Ctx>
        requires ::fixy::federation::CtxFitsFederationAdmission<Ctx, Org, Policy>
    [[gnu::noinline, gnu::zero_call_used_regs("used")]] [[nodiscard]] static constexpr FederationAdmission
    mint_federation_admission(Ctx const&, ::fixy::Secret<::foundation::core::SipKeyBytes>&& key) noexcept {
        return FederationAdmission{std::move(key)};
    }

    // A token for the peer whose handshake this is, or the reason for
    // the refusal.  The token of the local cipher comes back beside the
    // result on each path, with the brand that it came in with.  The token
    // for the peer is linear, so the Result gives it only to a consumer.
    // The result type holds the fresh brand where deduction cannot set it
    // (foundation/Brand.h).
    template <typename... Explicit, typename LocalBrand, typename Brand = CRUCIBLE_FRESH_BRAND>
        requires ::fixy::federation::AdmittanceNamesNoBrand<Explicit...>
    [[nodiscard]] constexpr ::fixy::Record<
        Permission<::fixy::federation::LocalCipherTag, LocalBrand>,
        ::fixy::Result<Permission<tag::FederatedPeer<Org>, ::foundation::brand::undeducible_brand_t<Brand>>,
                       ::fixy::federation::AdmittanceError>>
    mint_federation_admittance(Permission<::fixy::federation::LocalCipherTag, LocalBrand>&& local_cipher,
                               ::fixy::federation::FederationHandshake const& handshake) noexcept {
        ::fixy::Result<::fixy::Unit, ::fixy::federation::AdmittanceError> const verdict =
            verify_federation_handshake_(handshake);
        // The token names the fresh brand of this call, so it comes from this
        // frame and not from an arm of a match.
        for (::fixy::federation::AdmittanceError const reason : verdict.err()) {
            return {std::move(local_cipher), ::fixy::err(reason)};
        }
        return {std::move(local_cipher), Permission<tag::FederatedPeer<Org>, Brand>{federation_admission_key{}}};
    }

private:
    constexpr explicit FederationAdmission(::fixy::Secret<::foundation::core::SipKeyBytes>&& key) noexcept
        : admission_key_{std::move(key)} {}

    // The checks of the public fields and of the window come first, and
    // they record nothing.  The window records the nonce only after the
    // tag verifies.  The check depends on Org alone, so each brand of a
    // peer token shares one copy of it.  The moves of the admission key load
    // it into registers, and the check clears them before it returns, as the
    // doors of fixy/SipHash.h do.
    [[gnu::noinline, gnu::zero_call_used_regs("used")]]
    [[nodiscard]] constexpr ::fixy::Result<::fixy::Unit, ::fixy::federation::AdmittanceError>
    verify_federation_handshake_(::fixy::federation::FederationHandshake const& handshake) noexcept {
        using ::fixy::federation::AdmittanceError;
        using ::fixy::federation::NonceVerdict;
        if (handshake.org_id != ::fixy::federation::federation_org_id<Org>) {
            return ::fixy::err(AdmittanceError::OrgMismatch);
        }
        if (!handshake.peer_key_fingerprint.is_set()) {
            return ::fixy::err(AdmittanceError::MissingPeerKey);
        }
        return admission_window_.admit(handshake.nonce)
            .match(
                [this, &handshake](
                    ::fixy::federation::FreshNonce fresh) noexcept -> ::fixy::Result<::fixy::Unit, AdmittanceError> {
                    ::fixy::federation::HandshakeMessage const message = ::fixy::federation::handshake_message(
                        handshake.org_id, handshake.peer_key_fingerprint, handshake.nonce);
                    auto [kept, verified] = ::fixy::siphash::verify(
                        std::move(admission_key_), ::foundation::core::View<std::byte const>{message.view()},
                        ::fixy::federation::tag_of(handshake.mac));
                    admission_key_ = std::move(kept);
                    if (!verified) {
                        return ::fixy::err(AdmittanceError::BadMac);
                    }
                    admission_window_.record(std::move(fresh));
                    return ::fixy::Unit{};
                },
                [](NonceVerdict refused) noexcept -> ::fixy::Result<::fixy::Unit, AdmittanceError> {
                    switch (refused) {
                        case NonceVerdict::Missing:
                            return ::fixy::err(AdmittanceError::MissingNonce);
                        case NonceVerdict::Replayed:
                            return ::fixy::err(AdmittanceError::Replayed);
                        case NonceVerdict::TooOld:
                            return ::fixy::err(AdmittanceError::NonceTooOld);
                        case NonceVerdict::Fresh:
                        default:
                            ::fixy::unreachable();
                    }
                });
    }

    ::fixy::Secret<::foundation::core::SipKeyBytes> admission_key_;
    ::fixy::federation::ReplayWindow admission_window_{};
};
