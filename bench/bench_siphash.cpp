// The tag doors of fixy/SipHash.h over a classified key, and the hash over a
// raw key under them, at the sizes of a short message:
//
//   8 bytes    one word
//   32 bytes   the message of a federation handshake (fixy/Federation.h)
//
// Each door clears the registers and the frame that held the key before it
// returns.  So the difference between a door and the hash of one size is the
// cost of the Secret, of that clear and of the compare of verify.  A row of a
// door also moves the key back into its Secret, as each caller does.

#include <fixy/Core.h>
#include <fixy/Secret.h>
#include <fixy/SipHash.h>
#include <foundation/core/SipHash.h>

#include "bench_harness.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace fc = ::foundation::core;

inline constexpr std::size_t kHandshakeBytes = 32;

// N bytes that count up from first.
template <std::size_t N>
[[nodiscard]] fc::FixedArray<std::byte, N> counted_bytes(std::uint8_t first) noexcept {
    return fc::build_fixed_array<std::byte, N>([first](auto run) noexcept {
        std::uint8_t next = first;
        for (std::byte& byte : run) {
            byte = static_cast<std::byte>(next);
            ++next;
        }
    });
}

template <std::size_t N>
[[nodiscard]] bench::Report hash_row(::fixy::TextView name) noexcept {
    fc::SipKeyBytes const key = counted_bytes<fc::SipKeyBytes::size()>(1);
    fc::FixedArray<std::byte, N> const message = counted_bytes<N>(17);
    return bench::run(name, [&key, &message] {
        bench::do_not_optimize(message);
        auto const tag = fc::sip_hash(key, message.view());
        bench::do_not_optimize(tag);
    });
}

template <std::size_t N>
[[nodiscard]] bench::Report sign_row(::fixy::TextView name) noexcept {
    auto key = ::fixy::mint_secret<fc::SipKeyBytes>(counted_bytes<fc::SipKeyBytes::size()>(1));
    fc::FixedArray<std::byte, N> const message = counted_bytes<N>(17);
    return bench::run(name, [&key, &message] {
        bench::do_not_optimize(message);
        auto [kept, tag] = ::fixy::siphash::sign(std::move(key), message.view());
        key = std::move(kept);
        bench::do_not_optimize(tag);
    });
}

template <std::size_t N>
[[nodiscard]] bench::Report verify_row(::fixy::TextView name) noexcept {
    fc::SipKeyBytes const raw = counted_bytes<fc::SipKeyBytes::size()>(1);
    auto key = ::fixy::mint_secret<fc::SipKeyBytes>(raw);
    fc::FixedArray<std::byte, N> const message = counted_bytes<N>(17);
    fc::SipTag const tag = fc::sip_hash(raw, message.view());
    return bench::run(name, [&key, &message, &tag] {
        bench::do_not_optimize(message);
        auto [kept, matches] = ::fixy::siphash::verify(std::move(key), message.view(), tag);
        key = std::move(kept);
        bench::do_not_optimize(matches);
    });
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();
    const bench::JsonTail json = bench::env_json();

    bench::print("=== SipHash-2-4 ===\n\n");
    ::fixy::FixedArray<bench::Report, 6> reports{
        hash_row<8>("sip_hash           8 B"),   hash_row<kHandshakeBytes>("sip_hash          32 B"),
        sign_row<8>("siphash::sign      8 B"),   sign_row<kHandshakeBytes>("siphash::sign     32 B"),
        verify_row<8>("siphash::verify    8 B"), verify_row<kHandshakeBytes>("siphash::verify   32 B"),
    };
    bench::emit_reports_text(reports.view());
    bench::emit_reports_json(reports.view(), json);
    return 0;
}
