// read_word and write_low_bytes against a loop over the bytes, for each count and each order, at a
// distance of 1, 2, 4 and 8 bytes from the start of the owner.
//
// The run ends at the last byte of its owner, so the sanitizer sees a read or a write past it.

#include <fixy/Core.h>
#include <foundation/core/Keyed.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
using core::ByteOrder;

// A byte with no equal neighbour in a run of 8.
[[nodiscard]] constexpr std::byte pattern_at(std::size_t position) noexcept {
    return static_cast<std::byte>((position * 37 + 139) & 0xff);
}

// The word that the order gives, one byte at a time.
template <ByteOrder Order, std::size_t Count>
[[nodiscard]] std::uint64_t word_by_a_loop(core::View<std::byte const, Count> run) noexcept {
    std::uint64_t word = 0;
    std::size_t position = 0;
    for (std::byte const byte : run) {
        std::size_t const place = Order == ByteOrder::little ? position : Count - 1 - position;
        word |= std::uint64_t{core::bit_cast<std::uint8_t>(byte)} << (8 * place);
        ++position;
    }
    return word;
}

template <ByteOrder Order, std::size_t Count, std::size_t Offset>
[[nodiscard]] bool agrees_with_a_loop() noexcept {
    auto owner = ::fixy::mint_keyed(::fixy::fixed_array_owner<std::byte, Offset + Count>);
    owner.with_mut([](auto run) noexcept {
        std::size_t position = 0;
        for (std::byte& byte : run)
            byte = pattern_at(position++);
    });
    std::uint64_t const read = owner.with_view([](auto run) noexcept {
        return std::uint64_t{core::read_word<Order>(run.template window_at<Offset, Count>())};
    });
    bool const is_right = owner.with_view([read](auto run) noexcept {
        return read == word_by_a_loop<Order, Count>(run.template window_at<Offset, Count>());
    });

    // The bits past the run go, and no byte before the run changes.
    std::uint64_t const written = ~read;
    owner.with_mut([written](auto run) noexcept {
        auto tail = core::take_window_at<Offset, Count>(std::move(run));
        core::write_low_bytes<Order>(tail, core::wrapping_narrow<core::word_of_bytes_t<Count>>(written));
    });
    std::uint64_t const mask = Count == 8 ? ~std::uint64_t{0} : (std::uint64_t{1} << (8 * Count)) - 1;
    return is_right && owner.with_view([written, mask](auto run) noexcept {
        bool is_kept = true;
        for (std::size_t position = 0; position < Offset; ++position)
            is_kept = is_kept && *run.get(position).expect("the position is before the run") == pattern_at(position);
        return is_kept && word_by_a_loop<Order, Count>(run.template window_at<Offset, Count>()) == (written & mask);
    });
}

template <std::size_t Count, std::size_t... Offset>
[[nodiscard]] bool agrees_at_each_offset(std::index_sequence<Offset...>) noexcept {
    return (
        (agrees_with_a_loop<ByteOrder::little, Count, Offset>() && agrees_with_a_loop<ByteOrder::big, Count, Offset>())
        && ...);
}

template <std::size_t... Count>
[[nodiscard]] bool agrees_for_each_count(std::index_sequence<Count...>) noexcept {
    return (agrees_at_each_offset<Count + 1>(std::index_sequence<1, 2, 4, 8>{}) && ...);
}

}  // namespace

int main() {
    if (!agrees_for_each_count(std::make_index_sequence<8>{})) {
        ::fixy::report(::fixy::Sink::Err, "a word of bytes differs from the loop over its bytes\n");
        return 1;
    }
    return 0;
}
