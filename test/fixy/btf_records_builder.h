#pragma once

// The builder of type records of the BPF Type Format, for the tests of the
// BTF reader (test_os_btf.cpp) and of the CO-RE resolver
// (test_os_btf_core.cpp).  A builder appends type records, the words of the
// records after them and names, and gives the bytes of the records with
// their header, as the BPF compiler lays them out.

#include <fixy/Core.h>
#include <fixy/os/Btf.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test {

// The most bytes of a built part.
inline constexpr std::size_t kMostPartBytes = 1024;
using BtfPart = ::fixy::FixedList<std::uint8_t, kMostPartBytes>;
using BtfBlob = ::fixy::FixedList<std::uint8_t, 3 * kMostPartBytes>;

// Appends byte to part.  A part past its room ends the test.
template <std::size_t Room>
void push_byte(::fixy::FixedList<std::uint8_t, Room>& part, std::uint8_t byte) noexcept {
    if (part.append(byte).is_err()) ::fixy::fatal("a built part of the test holds at most its room");
}

// Appends the four bytes of word to part, low byte first.
template <std::size_t Room>
void push_word(::fixy::FixedList<std::uint8_t, Room>& part, std::uint32_t word) noexcept {
    for (std::uint32_t shift = 0; shift < 32; shift += 8) {
        push_byte(part, ::fixy::wrapping_narrow<std::uint8_t>(word >> shift));
    }
}

// A builder of type records: the type part, the string part, and the header
// that the bytes of the records start with.
class RecordsBuilder {
public:
    RecordsBuilder() noexcept { push_byte(strings_, 0); }

    // Appends a type record, and gives the id of the type.
    std::uint32_t type(std::uint32_t name, ::fixy::btf::Kind kind, std::uint16_t count, std::uint32_t size_or_type,
                       std::uint32_t kind_flag = 0) noexcept {
        return raw_type(name, std::to_underlying(kind), count, size_or_type, kind_flag);
    }

    // Appends a type record of the kind word kind, which can name no kind of
    // the format, and gives the id of the type.
    std::uint32_t raw_type(std::uint32_t name, std::uint32_t kind, std::uint16_t count, std::uint32_t size_or_type,
                           std::uint32_t kind_flag = 0) noexcept {
        push_word(types_, name);
        push_word(types_, (kind_flag << 31U) | (kind << 24U) | std::uint32_t{count});
        push_word(types_, size_or_type);
        return ++count_;
    }

    // Appends a word of the records after a type record.
    void word(std::uint32_t value) noexcept { push_word(types_, value); }

    // Appends a member of a struct or a union: its name, its type and its
    // offset word.
    void member(std::uint32_t name, std::uint32_t type, std::uint32_t offset) noexcept {
        word(name);
        word(type);
        word(offset);
    }

    // Appends text and its zero to the string part, and gives its offset.
    std::uint32_t name(::fixy::TextView text) noexcept {
        auto const offset = ::fixy::wrapping_narrow<std::uint32_t>(strings_.size());
        for (char const character : text)
            push_byte(strings_, ::fixy::bit_cast<std::uint8_t>(character));
        push_byte(strings_, 0);
        return offset;
    }

    // The header of the records as the builder lays them out.
    [[nodiscard]] ::fixy::btf::Header header() const noexcept {
        auto const type_bytes = ::fixy::wrapping_narrow<std::uint32_t>(types_.size());
        return ::fixy::btf::Header{.magic = ::fixy::btf::kMagic,
                                   .version = ::fixy::btf::kVersion,
                                   .flags = 0,
                                   .header_bytes = sizeof(::fixy::btf::Header),
                                   .type_offset = 0,
                                   .type_bytes = type_bytes,
                                   .string_offset = type_bytes,
                                   .string_bytes = ::fixy::wrapping_narrow<std::uint32_t>(strings_.size())};
    }

    // The bytes of the records with header, with the last cut bytes cut.
    [[nodiscard]] BtfBlob bytes(::fixy::btf::Header const& header, std::size_t cut = 0) const noexcept {
        BtfBlob blob{};
        push_byte(blob, ::fixy::wrapping_narrow<std::uint8_t>(header.magic));
        push_byte(blob, ::fixy::wrapping_narrow<std::uint8_t>(header.magic >> 8U));
        push_byte(blob, header.version);
        push_byte(blob, header.flags);
        push_word(blob, header.header_bytes);
        push_word(blob, header.type_offset);
        push_word(blob, header.type_bytes);
        push_word(blob, header.string_offset);
        push_word(blob, header.string_bytes);
        for (std::uint8_t const byte : types_.view())
            push_byte(blob, byte);
        for (std::uint8_t const byte : strings_.view())
            push_byte(blob, byte);
        BtfBlob cut_blob{};
        std::size_t const keep = blob.size() - cut;
        std::size_t index = 0;
        for (std::uint8_t const byte : blob.view()) {
            if (index++ < keep) push_byte(cut_blob, byte);
        }
        return cut_blob;
    }

    // The bytes of the records with the header of the builder.
    [[nodiscard]] BtfBlob bytes() const noexcept { return bytes(header()); }

    // Writes the last string byte with byte.
    void end_strings_with(std::uint8_t byte) noexcept {
        BtfPart changed{};
        std::size_t index = 0;
        for (std::uint8_t const old : strings_.view()) {
            push_byte(changed, ++index == strings_.size() ? byte : old);
        }
        strings_ = changed;
    }

private:
    BtfPart types_{};
    BtfPart strings_{};
    std::uint32_t count_ = 0;
};

}  // namespace crucible::test
