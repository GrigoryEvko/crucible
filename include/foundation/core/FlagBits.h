#pragma once

// A flag word whose bits are named by one scoped enum.  Two Bits over
// different enums are different types and do not compose, which is what
// stops a flag from one enum being written into another's word.
//
// The wrapper does not know which flags exclude each other.  A pair of
// mutually exclusive flags can still be set together, and enforcing
// that would need a per-enum statement of which sets are exclusive.

#include <foundation/Platform.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Text.h>
#include <foundation/reflect/EnumName.h>

#include <cstdint>
#include <initializer_list>
#include <type_traits>

namespace foundation::core {

// The enum takes ScopedEnum of foundation/reflect/EnumName.h: an unscoped
// enum converts to its underlying integer on its own, which would let a raw
// integer through the typed surface unannounced.
template <::foundation::reflect::ScopedEnum EnumType>
class [[nodiscard]] Bits {
public:
    using enum_type = EnumType;
    using underlying_type = std::underlying_type_t<EnumType>;

    static constexpr TextView wrapper_kind() noexcept { return TextView{"structural::Bits"}; }

private:
    underlying_type bits_{0};

    // The tag keeps the raw constructor out of brace initialization, so
    // `Bits<E>{42}` does not compile and every raw entry has to spell the
    // named factory.
    struct from_raw_tag_t {};
    constexpr Bits(from_raw_tag_t, underlying_type b) noexcept : bits_{b} {}

    [[nodiscard]] static constexpr underlying_type to_underlying(EnumType e) noexcept {
        return static_cast<underlying_type>(e);
    }

    // Each bit of the underlying type, the operand of a complement.  A word
    // of 8 or 16 bits promotes to int, and ~ of the int sets the bits above
    // the word.  An exclusive or with this constant keeps each bit inside the
    // word, so the result fits the word with no cut.
    static constexpr underlying_type all_bits_ =
        static_cast<underlying_type>(~std::uint64_t{0} >> (64 - 8 * sizeof(underlying_type)));

public:
    constexpr Bits() noexcept = default;

    constexpr Bits(std::initializer_list<EnumType> flags) noexcept {
        underlying_type acc = 0;
        for (EnumType f : flags) {
            acc = static_cast<underlying_type>(acc | to_underlying(f));
        }
        bits_ = acc;
    }

    [[nodiscard]] static constexpr Bits from_raw(underlying_type b) noexcept { return Bits{from_raw_tag_t{}, b}; }

    constexpr Bits(Bits const&) = default;
    constexpr Bits(Bits&&) = default;
    constexpr Bits& operator=(Bits const&) = default;
    constexpr Bits& operator=(Bits&&) = default;
    ~Bits() = default;

    constexpr void set(EnumType f) noexcept { bits_ = static_cast<underlying_type>(bits_ | to_underlying(f)); }
    constexpr void unset(EnumType f) noexcept {
        bits_ = static_cast<underlying_type>(bits_ & (to_underlying(f) ^ all_bits_));
    }
    constexpr void toggle(EnumType f) noexcept { bits_ = static_cast<underlying_type>(bits_ ^ to_underlying(f)); }
    constexpr void clear() noexcept { bits_ = 0; }

    [[nodiscard]] constexpr bool test(EnumType f) const noexcept {
        return (bits_ & to_underlying(f)) != underlying_type{0};
    }
    [[nodiscard]] constexpr bool none() const noexcept { return bits_ == underlying_type{0}; }
    [[nodiscard]] constexpr bool any() const noexcept { return bits_ != underlying_type{0}; }
    [[nodiscard]] constexpr int popcount() const noexcept {
        return ::foundation::core::popcount(static_cast<std::make_unsigned_t<underlying_type>>(bits_));
    }

    [[nodiscard]] constexpr underlying_type raw() const noexcept { return bits_; }

    [[nodiscard]] friend constexpr bool operator==(Bits, Bits) noexcept = default;

    // These are hidden friends rather than free templates.  Each
    // instantiation gets its own overload set, so an operand pair drawn
    // from two different enums finds no candidate at all.
    [[nodiscard]] friend constexpr Bits operator|(Bits a, Bits b) noexcept {
        return Bits{from_raw_tag_t{}, static_cast<underlying_type>(a.bits_ | b.bits_)};
    }
    [[nodiscard]] friend constexpr Bits operator&(Bits a, Bits b) noexcept {
        return Bits{from_raw_tag_t{}, static_cast<underlying_type>(a.bits_ & b.bits_)};
    }
    [[nodiscard]] friend constexpr Bits operator^(Bits a, Bits b) noexcept {
        return Bits{from_raw_tag_t{}, static_cast<underlying_type>(a.bits_ ^ b.bits_)};
    }
    [[nodiscard]] friend constexpr Bits operator~(Bits a) noexcept {
        return Bits{from_raw_tag_t{}, static_cast<underlying_type>(a.bits_ ^ all_bits_)};
    }

    [[nodiscard]] friend constexpr Bits operator|(Bits a, EnumType e) noexcept {
        return Bits{from_raw_tag_t{}, static_cast<underlying_type>(a.bits_ | to_underlying(e))};
    }
    [[nodiscard]] friend constexpr Bits operator|(EnumType e, Bits b) noexcept { return b | e; }
    [[nodiscard]] friend constexpr Bits operator&(Bits a, EnumType e) noexcept {
        return Bits{from_raw_tag_t{}, static_cast<underlying_type>(a.bits_ & to_underlying(e))};
    }

    constexpr Bits& operator|=(Bits other) noexcept {
        bits_ = static_cast<underlying_type>(bits_ | other.bits_);
        return *this;
    }
    constexpr Bits& operator|=(EnumType e) noexcept {
        bits_ = static_cast<underlying_type>(bits_ | to_underlying(e));
        return *this;
    }
    constexpr Bits& operator&=(Bits other) noexcept {
        bits_ = static_cast<underlying_type>(bits_ & other.bits_);
        return *this;
    }
    constexpr Bits& operator^=(Bits other) noexcept {
        bits_ = static_cast<underlying_type>(bits_ ^ other.bits_);
        return *this;
    }
};

}  // namespace foundation::core
