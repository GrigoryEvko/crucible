#pragma once

// The open door of a versioned session: two ends of a carrier that leaves
// its process agree on one version of a Versioned protocol, and each end
// gets the handle of that version (the section on versions of
// fixy/session/Fold.h).
//
// The caller moves the bytes, so the door does no I/O, and a test can run
// both ends on one thread.  Each end does four steps:
//
//   1. hello_offer<P>()         the offer frame: the versions of P, and the
//                               digest of its current version
//   2. agree_version<P>(peer)   the agreed version V, the lower of the two
//                               current versions, from the offer of the peer
//   3. hello_accept<P>(V)       the accept frame: V, and the digest of P at V
//   4. mint_versioned_session<P>(ctx, carrier, V, peer accept)
//                               the handle of version V, after the accept
//                               of the peer names V with the same digest, or
//                               the reason of a refusal, with the carrier
//                               when it is linear
//
// The downgrade of a hostile peer is bounded: agree_version refuses a
// version below the oldest version of either end, so a peer that offers a
// low current version cannot take this end below the oldest version that
// it speaks.  A peer whose accept names another version, or another digest
// at the agreed version, gets a refusal too, because one side runs a
// protocol that the other does not.
//
// The digest of a version reads the canonical form of the protocol of that
// version with each numbered label replaced by its number
// (numbered_labels_of of fixy/session/Fold.h), and the numbered id of each
// payload and shape (persisted_type_id of fixy/session/ShapeNumbers.h).  So
// a rename of a label, a payload or a namespace keeps it, and a change of a
// number or of the form of the protocol moves it.  A payload of a versioned
// protocol declares a stable_number, or the digest stops the build.  It
// reads the protocol and its dual in one order, so the two ends of a
// channel, which run dual protocols, give the same digest.  It reads no
// Otherwise arm, because the arm is a policy of the reader and no message
// of the wire, so a reader with the arm and a sender with no arm agree.
//
// The door takes a binary protocol.  A role of a global type with three or
// more roles opens one carrier for each peer.  The protocol of the carrier
// is pair_view_t<P, Peer> of fixy/session/Projection.h: the local type P of
// the role toward the role Peer.  So the door names the pair of roles, and
// the two ends of the carrier find one digest.

#include <fixy/session/Classification.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Hello.h>
#include <fixy/session/Protocol.h>
#include <fixy/session/ShapeNumbers.h>

#include <foundation/Linear.h>
#include <foundation/core/Choice.h>
#include <foundation/core/OneOf.h>
#include <foundation/reflect/Mix.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::session {

namespace detail::versioned {

// The numbered id of the canonical form of a protocol with its numbered
// labels and with no Otherwise arm.  An Offer whose arm goes can keep one
// label branch, and the canonical form writes that choice as its keyed step,
// as the dual of the sender spells it.  The id reads the stable_number of
// each payload and the roster number of each shape, and no name, so two
// builds give one digest, and a payload with no number stops the build
// (numbered_id of foundation/reflect/NumberedId.h).
[[nodiscard]] consteval std::uint64_t canonical_id_of(std::meta::info protocol) {
    const std::meta::info wire = transition::dropped_arms_of(protocol_registry, protocol, ^^UnknownWord);
    const std::meta::info positional =
        transition::binders_by_position(protocol_registry, transition::numbered_labels_of(protocol_registry, wire));
    return persisted_type_id(
        transition::fold(protocol_registry, positional, transition::canonical_algebra{protocol_registry}, 0),
        versioned_protocol_family);
}

// The digest of version `version` of the protocol: the ids of the protocol
// of the version and of its dual, the lower one first.  The two ends of a
// channel run dual protocols, so each end gets the same digest.
[[nodiscard]] consteval std::uint64_t digest_of_version(std::meta::info protocol, std::uint32_t version) {
    const std::meta::info at = transition::at_version_of(protocol_registry, protocol, version);
    const std::uint64_t own = canonical_id_of(at);
    const std::uint64_t dual = canonical_id_of(dual_type_of(at));
    return own < dual ? ::foundation::reflect::combine_ids(own, dual) : ::foundation::reflect::combine_ids(dual, own);
}

}  // namespace detail::versioned

// True when no message of P names a peer role.  The local type of one role
// of a global type names its peers, and its dual is the local type of no
// role, so the two ends of a carrier would find two digests.  Such a role
// opens the view of its pair with the peer of the carrier, pair_view_t of
// fixy/session/Projection.h, whose dual is the view of the peer.
template <typename P>
concept is_binary_protocol_v = detail::walks::named_peers_of(^^P).empty();

// The digest of version V of P, the same at the two ends of a channel.
template <typename P, std::uint32_t V>
    requires speaks_version_v<P, V> && is_binary_protocol_v<P>
inline constexpr std::uint64_t version_digest_v = detail::versioned::digest_of_version(^^P, V);

namespace detail::versioned {

// The digest of the version `version` of P, from the version V up.
// Complexity: linear in the count of the versions.
template <typename P, std::uint32_t V>
[[nodiscard]] constexpr std::uint64_t digest_from(std::uint32_t version) noexcept {
    if (version == V) return version_digest_v<P, V>;
    if constexpr (V < versions_of_v<P>.current) {
        return digest_from<P, V + 1>(version);
    } else {
        return 0;
    }
}

}  // namespace detail::versioned

// The digest of P at a version among its versions.
template <typename P>
    requires is_versioned_v<P> && is_binary_protocol_v<P>
[[nodiscard]] constexpr std::uint64_t own_digest_at(std::uint32_t version) noexcept {
    CRUCIBLE_PRE(versions_of_v<P>.oldest <= version && version <= versions_of_v<P>.current);
    return detail::versioned::digest_from<P, versions_of_v<P>.oldest>(version);
}

// Why the agreement on a version fails.
enum class VersionRefusalKind : std::uint8_t {
    // The hello frame of the peer is not valid, for the reason `frame`.
    frame_not_valid,
    // The two ends share no version: the lower current version, `version`,
    // is below the oldest version of one end.
    below_oldest,
    // The accept of the peer names another version, `version`.
    version_not_agreed,
    // The accept of the peer names the agreed version `version` with the
    // digest `theirs`, and P has another digest at that version
    // (own_digest_of).
    digest_mismatch,
};

// A refusal of the agreement.  Its fields fit 16 bytes, so it is an error
// value of a Result.  The digest of this end is a fact of P at the version,
// so the refusal holds only the digest of the peer.
struct VersionRefusal {
    VersionRefusalKind kind = VersionRefusalKind::frame_not_valid;
    HelloRefusal frame = HelloRefusal::truncated;
    std::uint16_t reserved = 0;
    std::uint32_t version = 0;
    std::uint64_t theirs = 0;
};

// The digest of this end at the version of a refusal of the kind
// digest_mismatch, beside the digest of the peer that it holds.
template <typename P>
    requires is_versioned_v<P> && is_binary_protocol_v<P>
[[nodiscard]] constexpr std::uint64_t own_digest_of(VersionRefusal refusal) noexcept {
    CRUCIBLE_PRE(refusal.kind == VersionRefusalKind::digest_mismatch);
    return own_digest_at<P>(refusal.version);
}

// Step 1: the offer frame of P.
template <typename P>
    requires is_versioned_v<P> && is_well_formed_v<P> && is_binary_protocol_v<P>
[[nodiscard]] constexpr HelloBytes hello_offer() noexcept {
    return encode_hello(
        HelloFrame{.versions = versions_of_v<P>, .digest = version_digest_v<P, versions_of_v<P>.current>});
}

// Step 2: the agreed version, from the offer frame of the peer.  The
// agreed version is the lower of the two current versions, and it is not
// below the oldest version of either end.
template <typename P>
    requires is_versioned_v<P> && is_well_formed_v<P> && is_binary_protocol_v<P>
[[nodiscard]] constexpr ::foundation::core::Result<std::uint32_t, VersionRefusal>
agree_version(::foundation::core::View<std::byte const> peer_offer) noexcept {
    auto const decoded = decode_hello(peer_offer);
    if (decoded.is_err()) {
        return ::foundation::core::err(VersionRefusal{.kind = VersionRefusalKind::frame_not_valid,
                                                      .frame = decoded.err().expect("the reason of the refusal")});
    }
    HelloFrame const peer = decode_hello(peer_offer).expect("the offer is valid");
    constexpr Versions own = versions_of_v<P>;
    std::uint32_t const agreed = own.current < peer.versions.current ? own.current : peer.versions.current;
    std::uint32_t const floor = own.oldest > peer.versions.oldest ? own.oldest : peer.versions.oldest;
    if (agreed < floor) {
        return ::foundation::core::err(VersionRefusal{.kind = VersionRefusalKind::below_oldest, .version = agreed});
    }
    return agreed;
}

// Step 3: the accept frame of P at the agreed version.
template <typename P>
    requires is_versioned_v<P> && is_well_formed_v<P> && is_binary_protocol_v<P>
[[nodiscard]] constexpr HelloBytes hello_accept(std::uint32_t version) noexcept {
    CRUCIBLE_PRE(versions_of_v<P>.oldest <= version && version <= versions_of_v<P>.current);
    return encode_hello(
        HelloFrame{.versions = Versions{.oldest = version, .current = version}, .digest = own_digest_at<P>(version)});
}

// The protocol that a handle of version V runs: the protocol of that version
// under a Versioned of that one version, so the reach rule of the carrier
// holds for it.
template <typename P, std::uint32_t V>
    requires speaks_version_v<P, V>
using one_version_t = Versioned<Versions{.oldest = V, .current = V}, at_version_t<P, V>>;

namespace detail::versioned {

template <typename P, typename Ctx, typename Resource, typename Offsets>
struct handles_of;

template <typename P, typename Ctx, typename Resource, std::uint32_t... Offsets>
struct handles_of<P, Ctx, Resource, std::integer_sequence<std::uint32_t, Offsets...>> {
    using type = ::foundation::core::OneOf<decltype(mint_session<one_version_t<P, versions_of_v<P>.oldest + Offsets>>(
        std::declval<Ctx const&>(), std::declval<Resource>()))...>;
};

// A OneOf holds two alternatives or more, so a protocol of one version
// gives the handle of that version itself.
template <typename P, typename Ctx, typename Resource>
struct handles_of<P, Ctx, Resource, std::integer_sequence<std::uint32_t, 0>> {
    using type = decltype(mint_session<one_version_t<P, versions_of_v<P>.oldest>>(std::declval<Ctx const&>(),
                                                                                  std::declval<Resource>()));
};

}  // namespace detail::versioned

// The handle of each version of P, one of them.  A protocol of one version
// gives the handle of that version and no OneOf.
template <typename P, typename Ctx, typename Resource>
    requires is_versioned_v<P>
using versioned_handles_t = typename detail::versioned::handles_of<
    P, Ctx, Resource,
    std::make_integer_sequence<std::uint32_t, versions_of_v<P>.current - versions_of_v<P>.oldest + 1>>::type;

namespace detail::versioned {

// The handle of the version `version`, from the version V up.  Complexity:
// linear in the count of the versions.
template <typename P, std::uint32_t V, typename Ctx, typename Resource>
[[nodiscard]] constexpr versioned_handles_t<P, Ctx, Resource> open_from(Ctx const& ctx, Resource carrier,
                                                                        std::uint32_t version) noexcept {
    if constexpr (V < versions_of_v<P>.current) {
        if (version != V) return open_from<P, V + 1, Ctx, Resource>(ctx, std::move(carrier), version);
    }
    return versioned_handles_t<P, Ctx, Resource>{mint_session<one_version_t<P, V>>(ctx, std::move(carrier))};
}

// Why the accept frame of the peer does not fit the agreed version, or no value when it fits.
template <typename P>
[[nodiscard]] constexpr ::foundation::core::Option<VersionRefusal>
refusal_of_accept(std::uint32_t version, ::foundation::core::View<std::byte const> peer_accept) noexcept {
    using ::foundation::core::some;
    auto const decoded = decode_hello(peer_accept);
    if (decoded.is_err()) {
        return some(VersionRefusal{.kind = VersionRefusalKind::frame_not_valid,
                                   .frame = decoded.err().expect("the reason of the refusal")});
    }
    HelloFrame const peer = decode_hello(peer_accept).expect("the accept is valid");
    if (peer.versions.oldest != version || peer.versions.current != version) {
        return some(VersionRefusal{.kind = VersionRefusalKind::version_not_agreed, .version = peer.versions.current});
    }
    if (peer.digest != own_digest_at<P>(version)) {
        return some(
            VersionRefusal{.kind = VersionRefusalKind::digest_mismatch, .version = version, .theirs = peer.digest});
    }
    return ::foundation::core::none;
}

}  // namespace detail::versioned

// The refusal of step 4: the reason, and the carrier, which no session took.  A carrier such as a
// socket owes its close, so the door does not end it.  The caller closes it, or reads another accept
// from it and opens it again.  A carrier need not have a default state, so the door gives the member
// its value.
template <typename Resource>
struct RefusedCarrier {
    VersionRefusal reason{};
    Resource carrier;
};

// The error of step 4: a RefusedCarrier for a carrier that holds a linear value, and the reason for
// each other carrier.  A carrier that is not linear owes nothing at its end, and a carrier that is a
// reference stays with the caller.
template <typename Resource>
using open_error_t =
    std::conditional_t<::foundation::linear::is_linear_v<Resource>, RefusedCarrier<Resource>, VersionRefusal>;

// Step 4: the handle of the agreed version over the carrier, after the
// accept frame of the peer names the same version with the same digest.
// Each refusal gives a linear carrier back (open_error_t).
// The result type is deduced, so a protocol with no versions, or a local
// type that names its peers, fails at the constraint alone.
template <typename P, typename Ctx, typename Resource>
    requires is_versioned_v<P> && is_binary_protocol_v<P> && CtxFitsSession<Ctx, P, Resource>
[[nodiscard]] constexpr auto mint_versioned_session(Ctx const& ctx, Resource carrier, std::uint32_t version,
                                                    ::foundation::core::View<std::byte const> peer_accept) noexcept {
    using Opened = ::foundation::core::Result<versioned_handles_t<P, Ctx, Resource>, open_error_t<Resource>>;
    CRUCIBLE_PRE(versions_of_v<P>.oldest <= version && version <= versions_of_v<P>.current);
    ::foundation::core::Option<VersionRefusal> refusal = detail::versioned::refusal_of_accept<P>(version, peer_accept);
    if (refusal.is_some()) {
        VersionRefusal const reason = std::move(refusal).expect("the test before this line found a refusal");
        if constexpr (::foundation::linear::is_linear_v<Resource>) {
            return Opened{
                ::foundation::core::err(RefusedCarrier<Resource>{.reason = reason, .carrier = std::move(carrier)})};
        } else {
            return Opened{::foundation::core::err(reason)};
        }
    }
    return Opened{
        detail::versioned::open_from<P, versions_of_v<P>.oldest, Ctx, Resource>(ctx, std::move(carrier), version)};
}

}  // namespace fixy::session
