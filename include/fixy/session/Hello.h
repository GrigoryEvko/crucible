#pragma once

// The hello frame of a versioned session: the frame that two ends exchange
// before a session over a carrier that leaves its process, so the two ends
// agree on one version of their protocol (the section on versions of
// fixy/session/Fold.h).
//
// The frame has one fixed layout of 32 bytes, and no change of the session
// layer changes it.  Each field stands little-endian on the wire, and the
// frame is written and read one byte at a time through encode_hello and
// decode_hello, never by a copy of a struct:
//
//   bytes  0 to  7   the magic, the ASCII text "CRUXHELO"
//   bytes  8 to  9   the version of this layout, 2
//   bytes 10 to 15   reserved, each zero
//   bytes 16 to 19   the oldest version that the sender speaks
//   bytes 20 to 23   the current version of the sender
//   bytes 24 to 31   a digest of the protocol that the sender runs
//
// The digest of layout 2 reads the numbered id of the protocol, and the
// digest of layout 1 read the names of its types, so the two digests of
// one protocol differ.  A decoder of layout version 2 refuses a frame of
// another layout version, and a frame whose reserved bytes are not zero,
// so a frame of an earlier or a later layout cannot pass for this one.  It
// also refuses a frame whose oldest version is after its current one.

#include <fixy/session/LabelWord.h>

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>

#include <cstddef>
#include <cstdint>

namespace fixy::session {

inline constexpr std::size_t hello_frame_size = 32;

// The byte offsets of the fields, and the width of each.
inline constexpr std::size_t hello_magic_at = 0;
inline constexpr std::size_t hello_layout_at = 8;
inline constexpr std::size_t hello_reserved_at = 10;
inline constexpr std::size_t hello_oldest_at = 16;
inline constexpr std::size_t hello_current_at = 20;
inline constexpr std::size_t hello_digest_at = 24;

// "CRUXHELO", read as eight little-endian bytes.
inline constexpr std::uint64_t hello_magic = 0x4F4C454858555243ULL;
inline constexpr std::uint16_t hello_layout_version = 2;

using HelloBytes = ::foundation::core::FixedArray<std::byte, hello_frame_size>;

// What a hello frame says: the versions that its sender speaks, and a
// digest of the protocol that the sender runs.
struct HelloFrame {
    Versions versions{};
    std::uint64_t digest = 0;
};

// Why a frame is not valid, each with its own reason.
enum class HelloRefusal : std::uint8_t {
    truncated,
    wrong_magic,
    unknown_layout,
    reserved_not_zero,
    versions_out_of_order,
};

namespace detail::hello {

// The byte at `at` of the little-endian form of `value`, whose field
// starts at `field_at`.
[[nodiscard]] constexpr std::byte byte_of(std::uint64_t value, std::size_t at, std::size_t field_at) noexcept {
    return std::byte{::foundation::core::wrapping_narrow<std::uint8_t>(value >> (8 * (at - field_at)))};
}

}  // namespace detail::hello

// The 32 bytes of a frame of layout version 2.  Complexity: constant.
[[nodiscard]] constexpr HelloBytes encode_hello(HelloFrame frame) noexcept {
    return ::foundation::core::build_fixed_array<std::byte, hello_frame_size>([frame](auto run) noexcept {
        std::size_t at = 0;
        for (std::byte& byte : run) {
            if (at < hello_layout_at) {
                byte = detail::hello::byte_of(hello_magic, at, hello_magic_at);
            } else if (at < hello_reserved_at) {
                byte = detail::hello::byte_of(hello_layout_version, at, hello_layout_at);
            } else if (at < hello_oldest_at) {
                byte = std::byte{0};
            } else if (at < hello_current_at) {
                byte = detail::hello::byte_of(frame.versions.oldest, at, hello_oldest_at);
            } else if (at < hello_digest_at) {
                byte = detail::hello::byte_of(frame.versions.current, at, hello_current_at);
            } else {
                byte = detail::hello::byte_of(frame.digest, at, hello_digest_at);
            }
            ++at;
        }
    });
}

// The frame of the first 32 bytes, or the reason that they are no frame of
// layout version 1.  Complexity: constant.
[[nodiscard]] constexpr ::foundation::core::Result<HelloFrame, HelloRefusal>
decode_hello(::foundation::core::View<std::byte const> bytes) noexcept {
    if (bytes.size() < hello_frame_size) return ::foundation::core::err(HelloRefusal::truncated);
    std::uint64_t magic = 0;
    std::uint32_t layout = 0;
    std::uint32_t oldest = 0;
    std::uint32_t current = 0;
    std::uint64_t digest = 0;
    bool is_reserved_zero = true;
    std::size_t at = 0;
    for (std::byte const byte : bytes) {
        if (at == hello_frame_size) break;
        std::uint8_t const value = static_cast<std::uint8_t>(byte);
        std::uint32_t const narrow_value = value;
        std::uint64_t const wide_value = value;
        if (at < hello_layout_at) {
            magic |= wide_value << (8 * (at - hello_magic_at));
        } else if (at < hello_reserved_at) {
            layout |= narrow_value << (8 * (at - hello_layout_at));
        } else if (at < hello_oldest_at) {
            is_reserved_zero = is_reserved_zero && value == 0;
        } else if (at < hello_current_at) {
            oldest |= narrow_value << (8 * (at - hello_oldest_at));
        } else if (at < hello_digest_at) {
            current |= narrow_value << (8 * (at - hello_current_at));
        } else {
            digest |= wide_value << (8 * (at - hello_digest_at));
        }
        ++at;
    }
    if (magic != hello_magic) return ::foundation::core::err(HelloRefusal::wrong_magic);
    if (layout != hello_layout_version) return ::foundation::core::err(HelloRefusal::unknown_layout);
    if (!is_reserved_zero) return ::foundation::core::err(HelloRefusal::reserved_not_zero);
    if (oldest > current) return ::foundation::core::err(HelloRefusal::versions_out_of_order);
    return HelloFrame{.versions = Versions{.oldest = oldest, .current = current}, .digest = digest};
}

}  // namespace fixy::session
