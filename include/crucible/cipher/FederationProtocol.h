#pragma once

// This file is the wire format, not a transport. It fixes the byte
// layout, the magic, the version stamp, and the rules every transport
// applies before it trusts an entry.
//
// The header is the encode image of FederationEntryHeader
// (foundation/core/Protocol.h), 48 bytes, with the payload immediately
// after it:
//
//  Offset Size  Field
//   0      4    magic                 'CFED' as a little-endian word
//   4      2    protocol_version      4
//   6      2    universe_cardinality  the sender's effect-atom count
//   8      4    payload_size          bytes following the header
//  12      1    key kind              1: BLAKE3 in its keyed mode
//  13      1    key width             32: the bytes of the digest
//  14     32    key digest
//  46      2    reserved              zero
//  48+   ...    payload               opaque bytes
//
// Key.  A federation key is the keyed hash of its content under the
// key of the federation: BLAKE3 in its keyed mode, with its native output
// of 32 bytes (foundation/core/KeyedHash.h).  A federation spans
// organizations, so a member can be hostile, and a member holds the key of
// the federation.  Under a known key a hash keeps only its collision
// resistance, and the birthday bound gives 2^(n/2) of it for n bits.  So
// the key takes 256 bits and not 128: 128 bits give 64 bits of resistance,
// which a member with resources can reach, and 256 bits give 128.  An id
// inside one process stays a 64-bit hash, because no peer chooses its
// input there.
//
// The kind and the width are part of the key, and decode refuses each
// other value of the two.  So a later change of the hash is a new kind or
// a new width that this reader refuses, never a silent collision of two
// hashes in one slot.
//
// The decode of an entry compares no payload with its key, because the
// key does not always name the payload.  A key of a content is the hash of
// the payload, and prove_payload of FederationEntryView makes the compare.
// A key of a computation is the hash of its identity, so nothing in the
// entry proves the payload, and unproven_payload gives it with the tag of
// data from outside.
//
// The cardinality stamp carries the append-only rule for effect atoms
// onto the wire. An atom's value never moves and a new atom takes the
// next free position. So a stamp at or below the receiver's own count
// means the receiver knows every atom the sender used. A stamp above
// it means the sender used atoms this receiver cannot interpret, and
// the entry is refused rather than read under a meaning that the
// receiver does not hold.
//
// Two key values never travel. A sentinel key, each byte of its digest
// 0xFF, is the empty-slot marker of an open-addressed table, and accepting
// one lets a peer poison its own lookup termination. A zero digest means
// the sender left the key unset, and accepting one aims traffic at the
// most vulnerable bucket on the far side. Both are refused on write and
// on read.
//
// The reserved word is written as zero and any other value is
// refused. That is what makes a later revision safe. A reader of this
// version rejects newer traffic outright instead of reading two
// bytes as something they are not.
//
// Each multi-byte field is little-endian in the image on each target, so
// the layout does not change with the host.
//
// The session protocol at the end of this header fixes the legal order
// of the messages around one entry.

#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Federation.h>
#include <fixy/Protocol.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>
#include <fixy/session/ContentAddressed.h>
#include <fixy/session/Global.h>
#include <fixy/session/Projection.h>
#include <fixy/session/Protocol.h>
#include <foundation/core/KeyedHash.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>
#include <foundation/reflect/StableNumber.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace crucible::cipher::federation {

// The bytes in memory read 'C', 'F', 'E', 'D' in increasing address
// order, which is the order a receiver scanning a stream meets them.
inline constexpr std::uint32_t FEDERATION_MAGIC = 0x44454643u;

// A version is compared for equality and never fallen back from. A
// header of another version is refused before the reader reads its key.
// The key of a version reads the identity of a computation in its own way, so
// one computation has a different key in each version:
//   version 2   the names of the types
//   version 3   the numbered identity, with a grade of use as one word
//   version 4   the numbered identity, with a grade of use as the number of
//               its class and its two counts (QttGrade of
//               foundation/algebra/lattices/QttSemiring.h)
inline constexpr std::uint16_t FEDERATION_PROTOCOL_V4 = 4u;

// The count of effect atoms of this build: the stamp that a sender writes,
// and the count that a receiver of this build states.  The check file of
// this header states that the count fits the 16-bit field.
inline constexpr std::uint16_t FEDERATION_UNIVERSE_CARDINALITY =
    static_cast<std::uint16_t>(::foundation::effects::effect_count);

// The hash of a federation key.
enum class FederationHashKind : std::uint8_t {
    // BLAKE3 in its keyed mode (foundation/core/KeyedHash.h).
    blake3_keyed = 1,
};

// The count of bytes of the digest of a federation key.
enum class FederationKeyWidth : std::uint8_t {
    bytes_32 = 32,
};

inline constexpr std::size_t FEDERATION_DIGEST_BYTES = 32;

// The key of the keyed hash of one federation, which each member holds.
// The key gives no secrecy against a member, because a member holds it.
// It keeps the keys of two federations apart, and an outsider who does
// not hold it cannot compute a key of the federation.
class FederationHashKey final {
public:
    constexpr explicit FederationHashKey(::fixy::View<std::byte const, FEDERATION_DIGEST_BYTES> bytes) noexcept {
        bytes_.copy_from(bytes);
    }

    // The key of the keyed hash.  Complexity: one read of the 32 bytes.
    [[nodiscard]] constexpr ::foundation::core::KeyedHashKeyBytes keyed_hash_key() const noexcept {
        return ::foundation::core::KeyedHashKeyBytes{bytes_.view()};
    }

private:
    ::fixy::FixedArray<std::byte, FEDERATION_DIGEST_BYTES> bytes_{};
};

// The identity of an entry on the wire: the kind and the width of its
// hash, and the digest.  A default key has a zero digest, which no entry
// carries.  The digest is bytes, so the key has no padding and its image
// is its 34 bytes in memory.  Each image whose kind and width name an
// enumerator is a key, a zero or a sentinel digest too, so decode can build
// one (decodes_each_image), and the reader of a header tests the digest.
class[[= ::fixy::derive_protocol{}]][[= ::fixy::decodes_each_image{}]] FederationKey final {
public:
    constexpr FederationKey() noexcept = default;

    // The key of a digest of keyed_hash.
    constexpr explicit FederationKey(::foundation::core::Hash256 digest) noexcept : digest_{digest.bytes()} {}

    [[nodiscard]] constexpr FederationHashKind kind() const noexcept { return kind_; }
    [[nodiscard]] constexpr FederationKeyWidth width() const noexcept { return width_; }
    [[nodiscard]] constexpr ::fixy::View<std::byte const, FEDERATION_DIGEST_BYTES> digest() const& noexcept {
        return digest_.view();
    }
    void digest() const&& = delete(CRUCIBLE_TEMPORARY_LENDER_REFUSAL);

    // Each byte of the digest is zero: the sender left the key unset.
    [[nodiscard]] constexpr bool is_zero() const noexcept { return has_each_byte_(std::byte{0}); }

    // Each byte of the digest is 0xFF: the empty-slot marker of a table.
    [[nodiscard]] constexpr bool is_sentinel() const noexcept { return has_each_byte_(std::byte{0xFF}); }

    [[nodiscard]] static constexpr FederationKey sentinel() noexcept {
        FederationKey key{};
        key.digest_.fill(std::byte{0xFF});
        return key;
    }

    [[nodiscard]] friend constexpr bool operator==(FederationKey const& left, FederationKey const& right) noexcept {
        return left.kind_ == right.kind_ && left.width_ == right.width_ && ::fixy::equal(left.digest_, right.digest_);
    }

private:
    [[nodiscard]] constexpr bool has_each_byte_(std::byte value) const noexcept {
        for (std::byte const byte : digest_) {
            if (byte != value) return false;
        }
        return true;
    }

    FederationHashKind kind_ = FederationHashKind::blake3_keyed;
    FederationKeyWidth width_ = FederationKeyWidth::bytes_32;
    ::fixy::FixedArray<std::byte, FEDERATION_DIGEST_BYTES> digest_{};
};

// The federation key of the bytes of a content under the key of the
// federation.  Complexity: one compression for each 64 bytes of the
// content (foundation/core/KeyedHash.h).
[[nodiscard]] constexpr FederationKey federation_key_of_bytes(FederationHashKey const& hash_key,
                                                              ::fixy::View<std::byte const> content) noexcept {
    return FederationKey{::foundation::core::keyed_hash(hash_key.keyed_hash_key(), content)};
}

// The federation key of a value: the keyed hash of its encode image.  The
// image holds no padding and has the same bytes on each target.
template <::fixy::Encodable T>
[[nodiscard]] constexpr FederationKey federation_key_of(FederationHashKey const& hash_key, T const& value) noexcept {
    const auto image = ::fixy::build_fixed_array<std::byte, ::fixy::encoded_size_v<T>>(
        [&value](auto run) noexcept { ::fixy::encode(value, std::move(run)); });
    return federation_key_of_bytes(hash_key, ::fixy::View<std::byte const>{image.view()});
}

// The part of the header that each version keeps: a reader reads it first,
// and it refuses a header of another version before it reads the rest.
struct[[= ::fixy::derive_protocol{}]] FederationEntryStamp {
    std::uint32_t magic = 0;
    std::uint16_t protocol_version = 0;
    std::uint16_t universe_cardinality = 0;
};

// The header is the payload of the header message of the session protocol
// below, so it declares its number of that protocol.
struct[[= ::fixy::derive_protocol{}]][[= ::foundation::reflect::stable_number{5}]] FederationEntryHeader {
    FederationEntryStamp stamp{};
    std::uint32_t payload_size = 0;
    FederationKey key{};
    [[= ::fixy::pad_part{}]] std::uint16_t reserved = 0;
};

inline constexpr std::size_t FEDERATION_STAMP_BYTES = ::fixy::encoded_size_v<FederationEntryStamp>;
inline constexpr std::size_t FEDERATION_HEADER_BYTES = ::fixy::encoded_size_v<FederationEntryHeader>;

// The offsets of the two bytes of the key that decode can refuse.
inline constexpr std::uint32_t FEDERATION_KEY_KIND_OFFSET = FEDERATION_STAMP_BYTES + 4;
inline constexpr std::uint32_t FEDERATION_KEY_WIDTH_OFFSET = FEDERATION_KEY_KIND_OFFSET + 1;

enum class FederationError : std::uint8_t {
    None = 0,
    BadMagic = 1,
    UnsupportedVersion = 2,
    UniverseCardinalityTooHigh = 3,
    SentinelKey = 4,
    ZeroKey = 5,
    ReservedNonZero = 6,
    TruncatedHeader = 7,
    TruncatedPayload = 8,
    OutputBufferTooSmall = 9,
    UnsupportedHashKind = 10,
    UnsupportedKeyWidth = 11,
    PayloadKeyMismatch = 12,
};

// The name is the enumerator's identifier, read by reflection, so a new
// error cannot be added without a name.  A value that no enumerator
// holds prints "<unknown FederationError>".
[[nodiscard]] inline constexpr ::fixy::TextView federation_error_name(FederationError e) noexcept {
    return ::foundation::core::enum_name_text(e);
}

// The error of a header that decode refuses.  Three parts of the header
// can hold no value: the kind and the width of the key, and the reserved
// word.
[[nodiscard]] inline constexpr FederationError federation_error_of_fault(::fixy::DecodeFault fault) noexcept {
    if (fault.refusal() == ::fixy::DecodeRefusal::pad_byte) return FederationError::ReservedNonZero;
    if (fault.offset() == FEDERATION_KEY_KIND_OFFSET) return FederationError::UnsupportedHashKind;
    CRUCIBLE_FATAL_INVARIANT(fault.offset() == FEDERATION_KEY_WIDTH_OFFSET);
    return FederationError::UnsupportedKeyWidth;
}

// The rejection rules are checked in the body and reported, rather
// than asserted as preconditions. A caller that hands over a buffer
// too small, or a key it forgot to fill in, deserves an error it can
// route, not a terminated process.

// The entry goes into the run of out_buf, the ViewMut of a frame: the header
// in the first bytes, and the payload after it.
template <class Brand, std::size_t Extent>
[[nodiscard]] inline ::fixy::Result<std::size_t, FederationError>
serialize_federation_entry(::fixy::ViewMut<std::byte, Brand, Extent> out_buf, FederationKey const& key,
                           ::fixy::View<std::byte const> payload) noexcept {
    if (key.is_sentinel()) {
        return ::fixy::err(FederationError::SentinelKey);
    }
    if (key.is_zero()) {
        return ::fixy::err(FederationError::ZeroKey);
    }

    // The payload size is a 32-bit field of the header.
    CRUCIBLE_TRY(payload_size,
                 ::fixy::narrow<std::uint32_t>(payload.size()).ok_or(FederationError::OutputBufferTooSmall));

    const std::size_t total_bytes = FEDERATION_HEADER_BYTES + payload.size();
    if (out_buf.size() < total_bytes) {
        return ::fixy::err(FederationError::OutputBufferTooSmall);
    }

    const FederationEntryHeader hdr{
        .stamp =
            FederationEntryStamp{
                .magic = FEDERATION_MAGIC,
                .protocol_version = FEDERATION_PROTOCOL_V4,
                .universe_cardinality = FEDERATION_UNIVERSE_CARDINALITY,
            },
        .payload_size = payload_size,
        .key = key,
        .reserved = 0,
    };
    auto [header_bytes, rest] = ::fixy::split_at(std::move(out_buf), FEDERATION_HEADER_BYTES)
                                    .expect("the size check puts the header inside the buffer");
    ::fixy::encode(hdr, ::fixy::take_window<FEDERATION_HEADER_BYTES>(std::move(header_bytes), 0)
                            .expect("the header part holds the header"));

    // An entry with no payload bytes is valid and meaningful. It
    // announces the key, and the receiver looks the artifact up in its
    // own store from the key.
    if (payload.size() != 0) {
        ::fixy::copy(::fixy::take_window(std::move(rest), 0, payload.size())
                         .expect("the size check puts the payload inside the buffer"),
                     payload)
            .expect("the window holds the count of the payload");
    }

    return total_bytes;
}

// The receiver's own atom count arrives as an argument instead of
// being read from a global, so a test can stand in as a newer or an
// older peer.
[[nodiscard]] inline ::fixy::Result<FederationEntryHeader, FederationError>
deserialize_federation_header(::fixy::View<std::byte const> in_buf, std::uint16_t receiver_cardinality) noexcept {
    CRUCIBLE_TRY(header_bytes, in_buf.window<FEDERATION_HEADER_BYTES>(0).ok_or(FederationError::TruncatedHeader));

    // Each bit pattern of the stamp is a value, so its decode cannot
    // fail.  The stamp comes first, so a header of another version is
    // refused for its version and not for a byte of its key.
    const FederationEntryStamp stamp =
        ::fixy::decode<FederationEntryStamp>(
            header_bytes.window<FEDERATION_STAMP_BYTES>(0).expect("the stamp is the start of the header"))
            .expect("each bit pattern of the stamp is a value");

    if (stamp.magic != FEDERATION_MAGIC) {
        return ::fixy::err(FederationError::BadMagic);
    }

    if (stamp.protocol_version != FEDERATION_PROTOCOL_V4) {
        return ::fixy::err(FederationError::UnsupportedVersion);
    }

    CRUCIBLE_TRY(hdr, ::fixy::decode<FederationEntryHeader>(header_bytes).map_err(federation_error_of_fault));

    // A sender at or below this count used only atoms this receiver
    // already knows, which is the safe direction of the append-only
    // rule.
    if (hdr.stamp.universe_cardinality > receiver_cardinality) {
        return ::fixy::err(FederationError::UniverseCardinalityTooHigh);
    }

    if (hdr.key.is_sentinel()) {
        return ::fixy::err(FederationError::SentinelKey);
    }
    if (hdr.key.is_zero()) {
        return ::fixy::err(FederationError::ZeroKey);
    }

    const std::size_t bytes_after_header = in_buf.size() - FEDERATION_HEADER_BYTES;
    if (hdr.payload_size > bytes_after_header) {
        return ::fixy::err(FederationError::TruncatedPayload);
    }

    return hdr;
}

namespace detail {
struct FederationEntryDoor;
}  // namespace detail

// The payload of an entry that no one compared with its key.
using UnprovenFederationPayload = ::fixy::Tagged<::fixy::View<std::byte const>, ::fixy::tags::source::External>;

// A decoded entry.  Its header passed each check of
// deserialize_federation_header, and its payload passed none.  So the payload
// has no plain accessor, and the two doors say what the caller knows of it.
// Only deserialize_untrusted_federation_entry makes a view.
//
// The payload borrows the input buffer. It stays valid only while that
// buffer does.
class [[nodiscard]] FederationEntryView {
public:
    [[nodiscard]] constexpr FederationEntryHeader header() const noexcept { return header_; }

    // The payload of an entry whose key is the hash of its content, or
    // PayloadKeyMismatch when the payload does not hash to the key under
    // hash_key.  Complexity: one hash of the payload.
    [[nodiscard]] constexpr ::fixy::Result<::fixy::View<std::byte const>, FederationError>
    prove_payload(::foundation::core::KeyedHashKeyBytes const& hash_key) const noexcept {
        if (FederationKey{::foundation::core::keyed_hash(hash_key, payload_)} != header_.key) {
            return ::fixy::err(FederationError::PayloadKeyMismatch);
        }
        return payload_;
    }

    // The payload with no proof.  The key of a computation names no content, so
    // a receiver of its entry can compare only the key of the header.  The tag
    // gives no read of the bytes before fixy::validate with the validator of
    // their format.
    [[nodiscard]] constexpr UnprovenFederationPayload unproven_payload() const noexcept {
        return ::fixy::mint_tagged<::fixy::tags::source::External>(payload_);
    }

private:
    friend struct detail::FederationEntryDoor;

    constexpr FederationEntryView(FederationEntryHeader header, ::fixy::View<std::byte const> payload) noexcept
        : header_{header}, payload_{payload} {}

    FederationEntryHeader header_{};
    ::fixy::View<std::byte const> payload_{};
};

namespace detail {

// The one maker of a view.  Only deserialize_untrusted_federation_entry calls it.
struct FederationEntryDoor {
    [[nodiscard]] static constexpr FederationEntryView make(FederationEntryHeader header,
                                                            ::fixy::View<std::byte const> payload) noexcept {
        return FederationEntryView{header, payload};
    }
};

}  // namespace detail

[[nodiscard]] inline ::fixy::Result<FederationEntryView, FederationError>
deserialize_untrusted_federation_entry(::fixy::View<std::byte const> in_buf,
                                       std::uint16_t receiver_cardinality) noexcept {
    CRUCIBLE_TRY(header, deserialize_federation_header(in_buf, receiver_cardinality));

    return detail::FederationEntryDoor::make(header,
                                             in_buf.window(FEDERATION_HEADER_BYTES, header.payload_size)
                                                 .expect("the header check puts the payload inside the buffer"));
}

// The peer token comes only from the federation door of
// fixy/Federation.h, so a caller that holds one admitted a peer of Org.
// The tag of the view is the tag of that token.  It records where the
// view came from and is no check: fixy::Tagged lets any caller mint a
// value under this tag.
template <typename Org, typename Brand>
[[nodiscard]] inline ::fixy::Result<
    ::fixy::Tagged<FederationEntryView, ::foundation::permissions::tag::FederatedPeer<Org>>, FederationError>
deserialize_federation_entry(const ::foundation::permissions::Permission<
                                 ::foundation::permissions::tag::FederatedPeer<Org>, Brand>& peer_permission,
                             ::fixy::View<std::byte const> in_buf, std::uint16_t receiver_cardinality) noexcept {
    (void)peer_permission;

    CRUCIBLE_TRY(view, deserialize_untrusted_federation_entry(in_buf, receiver_cardinality));
    return ::fixy::mint_tagged<::foundation::permissions::tag::FederatedPeer<Org>>(view);
}

[[nodiscard]] inline constexpr bool federation_accepts_cardinality(std::uint16_t sender_cardinality,
                                                                   std::uint16_t receiver_cardinality) noexcept {
    return sender_cardinality <= receiver_cardinality;
}

// ── The session protocol ─────────────────────────────────────────────
//
// The protocol has three roles.  The sender sends the header of an
// entry to the coordinator, and the coordinator sends an Ack back.  The
// coordinator then sends a pull request to the receiver, and the
// receiver sends the body.  The coordinator is a role of the global
// type, so the protocol is one description of three parties and not two
// binary descriptions with no relation.
//
// The global type is written on fixy/session/Global.h, and each local
// type below is its projection (fixy/session/Projection.h) onto one role.
// The header states each local type, and the check file of the header
// proves that each one is the projection, so a unit that includes the
// header compiles no projection.  A carrier states its network model
// (fixy/session/NetworkModel.h).  The protocol has no choice, and the
// coordinator receives from two senders.  So it is implementable on
// per-pair FIFO and on a bag, but not on a mailbox (fixy/session/Network.h),
// and the check file proves that too.  A mint that gives the handle of a
// role must first ask ::fixy::session::CarrierImplements with the global
// type and the carrier.
//
// The protocol of a role is its local type under a Versioned root, so it
// can travel between hosts, and each label has a wire number.  A carrier
// joins two roles, so a role opens one carrier for each peer through the
// versioned door (fixy/session/VersionedSession.h).  The protocol of that
// carrier is pair_view_t<SenderProto<>, CoordRole> of
// fixy/session/Projection.h, and the coordinator opens its dual,
// pair_view_t<CoordProto<>, SenderRole>.
//
// No production file makes the handle of a role, so this header carries
// the types and no mint.

struct[[= ::foundation::reflect::stable_number{10}]] SenderRole {};
struct[[= ::foundation::reflect::stable_number{11}]] ReceiverRole {};
struct[[= ::foundation::reflect::stable_number{12}]] CoordRole {};

// The label of each message of the global type, with its wire number.  Each
// payload, tag and role of the protocol declares a number of its own too, so
// the hello digest of a pair reads numbers and no name
// (fixy/session/VersionedSession.h).
struct[[= ::foundation::reflect::stable_number{1}]] HeaderLabel {};
struct[[= ::foundation::reflect::stable_number{2}]] AckLabel {};
struct[[= ::foundation::reflect::stable_number{3}]] PullLabel {};
struct[[= ::foundation::reflect::stable_number{4}]] BodyLabel {};

// The versions of the session protocol.  They are not the version of the
// entry header, FEDERATION_PROTOCOL_V4, which the entry carries.
inline constexpr ::fixy::session::Versions FEDERATION_SESSION_VERSIONS{.oldest = 1, .current = 1};

struct[[= ::foundation::reflect::stable_number{9}]] AnyFederationKey {};

// The acknowledgement of a header by the coordinator: the key of the entry.
struct[[= ::foundation::reflect::stable_number{6}]] FederationAck {
    FederationKey key{};
};

// The request of the coordinator for the body of an entry: its key.
struct[[= ::foundation::reflect::stable_number{7}]] FederationPull {
    FederationKey key{};
};

// The body of an entry in a message.  A message can cross hosts, so it owns
// its bytes, and a borrow of the input buffer cannot stand in a message.
// The codec reads an entry in place through FederationEntryView, and
// copy_federation_body below makes the one copy of the body.
struct[[= ::foundation::reflect::stable_number{8}]] FederationEntryBody {
    ::fixy::HeapArray<std::byte, ::fixy::HandedOn> bytes{};
};

// The owned body of an entry: a copy of the bytes of its payload in new
// storage of allocation.  Complexity: one allocation and a copy of each byte.
[[nodiscard]] inline FederationEntryBody copy_federation_body(::foundation::effects::Alloc allocation,
                                                              ::fixy::View<std::byte const> payload) noexcept {
    return FederationEntryBody{.bytes = ::fixy::mint_heap_array_copy<std::byte>(allocation, payload)};
}

// The messages of one federation key.  The tag names the computation whose
// key the message carries, so a message of one computation does not stand
// in the protocol of another.
template <typename KeyTag = AnyFederationKey>
using Ack = ::fixy::Tagged<FederationAck, KeyTag>;

template <typename KeyTag = AnyFederationKey>
using PullRequest = ::fixy::Tagged<FederationPull, KeyTag>;

template <typename KeyTag = AnyFederationKey>
using FederationEntryPayload = ::fixy::Tagged<FederationEntryBody, KeyTag>;

template <typename KeyTag = AnyFederationKey>
using HeaderPayload = ::fixy::session::ContentAddressed<FederationEntryHeader>;

template <typename KeyTag = AnyFederationKey>
using BodyPayload = ::fixy::session::ContentAddressed<FederationEntryPayload<KeyTag>>;

template <typename KeyTag = AnyFederationKey>
using FederationGlobal = ::fixy::session::global::Rec<::fixy::session::global::Msg<
    SenderRole, CoordRole, HeaderLabel, HeaderPayload<KeyTag>,
    ::fixy::session::global::Msg<
        CoordRole, SenderRole, AckLabel, Ack<KeyTag>,
        ::fixy::session::global::Msg<CoordRole, ReceiverRole, PullLabel, PullRequest<KeyTag>,
                                     ::fixy::session::global::Msg<ReceiverRole, CoordRole, BodyLabel,
                                                                  BodyPayload<KeyTag>,
                                                                  ::fixy::session::global::Var>>>>>;

// A projection gives a queue and a local type.  At the start of the
// protocol each queue is empty, so the local type of a role is the local
// type of the projection.
template <typename KeyTag = AnyFederationKey>
using SenderLocal = ::fixy::session::Loop<::fixy::session::Send<
    ::fixy::session::PeerMsg<CoordRole, HeaderLabel, HeaderPayload<KeyTag>>,
    ::fixy::session::Recv<::fixy::session::PeerMsg<CoordRole, AckLabel, Ack<KeyTag>>, ::fixy::session::Continue>>>;

template <typename KeyTag = AnyFederationKey>
using ReceiverLocal = ::fixy::session::Loop<
    ::fixy::session::Recv<::fixy::session::PeerMsg<CoordRole, PullLabel, PullRequest<KeyTag>>,
                          ::fixy::session::Send<::fixy::session::PeerMsg<CoordRole, BodyLabel, BodyPayload<KeyTag>>,
                                                ::fixy::session::Continue>>>;

template <typename KeyTag = AnyFederationKey>
using CoordLocal = ::fixy::session::Loop<::fixy::session::Recv<
    ::fixy::session::PeerMsg<SenderRole, HeaderLabel, HeaderPayload<KeyTag>>,
    ::fixy::session::Send<::fixy::session::PeerMsg<SenderRole, AckLabel, Ack<KeyTag>>,
                          ::fixy::session::Send<::fixy::session::PeerMsg<ReceiverRole, PullLabel, PullRequest<KeyTag>>,
                                                ::fixy::session::Recv<::fixy::session::PeerMsg<ReceiverRole, BodyLabel,
                                                                                               BodyPayload<KeyTag>>,
                                                                      ::fixy::session::Continue>>>>>;

// The protocol of each role: its local type under the versions of the
// session protocol.
template <typename KeyTag = AnyFederationKey>
using SenderProto = ::fixy::session::Versioned<FEDERATION_SESSION_VERSIONS, SenderLocal<KeyTag>>;

template <typename KeyTag = AnyFederationKey>
using ReceiverProto = ::fixy::session::Versioned<FEDERATION_SESSION_VERSIONS, ReceiverLocal<KeyTag>>;

template <typename KeyTag = AnyFederationKey>
using CoordProto = ::fixy::session::Versioned<FEDERATION_SESSION_VERSIONS, CoordLocal<KeyTag>>;

template <typename Role, typename Proto, typename KeyTag = AnyFederationKey>
struct role_protocol_matches : std::false_type {};

template <typename KeyTag>
struct role_protocol_matches<SenderRole, SenderProto<KeyTag>, KeyTag> : std::true_type {};

template <typename KeyTag>
struct role_protocol_matches<ReceiverRole, ReceiverProto<KeyTag>, KeyTag> : std::true_type {};

template <typename KeyTag>
struct role_protocol_matches<CoordRole, CoordProto<KeyTag>, KeyTag> : std::true_type {};

template <typename Role, typename Proto, typename KeyTag = AnyFederationKey>
inline constexpr bool role_protocol_matches_v = role_protocol_matches<Role, Proto, KeyTag>::value;

}  // namespace crucible::cipher::federation
