#pragma once

// An address word with a mark in its low bits, such as the head of a bin of
// the allocator with its erased mark.
//
//   MarkedAddress<Tag, Mark>
//     One 64-bit word: an address whose low bits are zero, joined with one
//     mark of the scoped enum Mark in those bits.  The enumerators of Mark
//     hold the values 0 to N - 1 (DenseEnum of foundation/reflect/EnumName.h),
//     and the value 0 is the word with no mark.  The mark takes the low
//     bit_width(N - 1) bits (mark_bits), so each address has the alignment
//     2^mark_bits.  The Tag names the domain, so the head of a bin and a link
//     of a list are two types.
//
//     The mark changes no bit of the address.  So a limit at the alignment
//     orders the word as it orders the address: word() >= limit exactly when
//     address() >= limit, for each mark.  And word() <= limit + mark_mask
//     exactly when address() <= limit.
//
// Doors
//   mint_marked_address<Tag, Mark>(address)
//                         the address with no mark, or no value for an
//                         address with a low bit set
//   MarkedAddress<Tag, Mark>{}
//                         the address 0 with no mark, the zero word
//   No other door builds a MarkedAddress, and its seal refuses a byte route.
//
// Reads
//   address()             the address: one AND
//   mark()                the mark: one AND
//   word()                the whole word, for a compare with a limit
//   with_mark(mark)       the address with the mark: one OR on the address
//   with_top_mark()       the address with the mark whose bits are all one, when
//                         an enumerator names it: one OR on the word
//   address_under_top_mark()
//                         the address of a word with that mark: one subtract
//   advanced(step)        the address step bytes up, with the same mark: one
//                         add.  The step is a multiple of the alignment
//   retreated(step)       the address step bytes down, with the same mark:
//                         one subtract

#include <foundation/ByteSeal.h>
#include <foundation/Platform.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Number.h>
#include <foundation/reflect/EnumName.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core {

// The domain and the marks of a marked address: a class tag, and a dense
// scoped enum of an unsigned type with 2 to 64 marks.  So the marks take 1 to
// 6 low bits, and each address keeps its bits above them.
template <class Tag, class Mark>
concept MarkedAddressDomain =
    std::is_class_v<Tag> && ::foundation::reflect::DenseEnum<Mark> && UnsignedInteger<std::underlying_type_t<Mark>>
    && ::foundation::reflect::enum_count<Mark> >= 2 && ::foundation::reflect::enum_count<Mark> <= 64;

// The mark of one bit: clear or set, such as the mark of a link whose node a
// remove took, in a list with no lock.
enum class MarkBit : std::uint8_t {
    clear,
    set,
};

template <class Tag, class Mark>
    requires MarkedAddressDomain<Tag, Mark>
class MarkedAddress;

// The key of the constructor of a word that a door checked.  Only a
// MarkedAddress builds or copies the key.  The constructors are
// user-provided, so no byte route builds a key.
class MarkedAddressKey final {
    template <class Tag, class Mark>
        requires MarkedAddressDomain<Tag, Mark>
    friend class ::foundation::core::MarkedAddress;

    constexpr MarkedAddressKey() noexcept {}
    constexpr MarkedAddressKey(MarkedAddressKey const& /*other*/) noexcept {}

public:
    MarkedAddressKey& operator=(MarkedAddressKey const&) = delete("a key of a marked address lives for one build");
};

template <class Tag, class Mark>
    requires MarkedAddressDomain<Tag, Mark>
[[nodiscard]] constexpr Option<MarkedAddress<Tag, Mark>> mint_marked_address(std::uint64_t address) noexcept;

template <class Tag, class Mark>
    requires MarkedAddressDomain<Tag, Mark>
class MarkedAddress final {
public:
    using tag_type = Tag;
    using mark_type = Mark;

    // The low bits that hold the mark, and the alignment of each address.
    static constexpr int mark_bits =
        ::foundation::core::bit_width(std::uint64_t{::foundation::reflect::enum_count<Mark> - 1});
    static constexpr std::uint64_t mark_mask = (std::uint64_t{1} << mark_bits) - 1;
    static constexpr std::uint64_t alignment = std::uint64_t{1} << mark_bits;

private:
    std::uint64_t word_{0};
    // The seal closes the byte routes: std::bit_cast and a lifetime start
    // over bytes would give a mark that no enumerator names.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr MarkedAddress(MarkedAddressKey /*key*/, std::uint64_t word) noexcept : word_{word} {}

    // The word of an address that the mint checked.
    [[nodiscard]] static constexpr MarkedAddress from_checked_(std::uint64_t address) noexcept {
        return MarkedAddress{MarkedAddressKey{}, address};
    }

    template <class FriendTag, class FriendMark>
        requires MarkedAddressDomain<FriendTag, FriendMark>
    friend constexpr Option<MarkedAddress<FriendTag, FriendMark>> mint_marked_address(std::uint64_t address) noexcept;

public:
    // The address 0 with no mark.
    constexpr MarkedAddress() noexcept = default;

    [[nodiscard]] constexpr std::uint64_t address() const noexcept { return word_ & ~mark_mask; }
    [[nodiscard]] constexpr Mark mark() const noexcept {
        return static_cast<Mark>(::foundation::core::wrapping_narrow<std::underlying_type_t<Mark>>(word_ & mark_mask));
    }
    [[nodiscard]] constexpr std::uint64_t word() const noexcept { return word_; }

    [[nodiscard]] constexpr MarkedAddress with_mark(Mark marked) const noexcept {
        return MarkedAddress{MarkedAddressKey{},
                             address() | std::uint64_t{static_cast<std::underlying_type_t<Mark>>(marked)}};
    }
    // The address with the mark whose bits are all one.  No bit of another mark
    // can stay, so the word needs no AND before the OR.
    [[nodiscard]] constexpr MarkedAddress with_top_mark() const noexcept
        requires(::foundation::reflect::enum_count<Mark> == mark_mask + 1)
    {
        return MarkedAddress{MarkedAddressKey{}, word_ | mark_mask};
    }
    // The address of a word whose mark has each bit one.  A compiler adds the
    // subtract to the offset of the access, so the access needs no AND.  The check
    // is a fatal invariant, because the push of the static library foundation calls
    // it, and a fatal invariant imports no contract machinery.
    [[nodiscard]] constexpr std::uint64_t address_under_top_mark() const noexcept
        requires(::foundation::reflect::enum_count<Mark> == mark_mask + 1)
    {
        CRUCIBLE_FATAL_INVARIANT((word_ & mark_mask) == mark_mask);
        return word_ - mark_mask;
    }
    [[nodiscard]] constexpr MarkedAddress advanced(std::uint64_t step) const noexcept {
        CRUCIBLE_PRE((step & mark_mask) == 0);
        return MarkedAddress{MarkedAddressKey{}, word_ + step};
    }
    [[nodiscard]] constexpr MarkedAddress retreated(std::uint64_t step) const noexcept {
        CRUCIBLE_PRE((step & mark_mask) == 0);
        return MarkedAddress{MarkedAddressKey{}, word_ - step};
    }

    [[nodiscard]] friend constexpr bool operator==(MarkedAddress left, MarkedAddress right) noexcept {
        return left.word_ == right.word_;
    }
};

// The address with no mark, or no value for an address with a low bit set
// (the doors).  Complexity: one test.
template <class Tag, class Mark>
    requires MarkedAddressDomain<Tag, Mark>
[[nodiscard]] constexpr Option<MarkedAddress<Tag, Mark>> mint_marked_address(std::uint64_t address) noexcept {
    if ((address & MarkedAddress<Tag, Mark>::mark_mask) != 0) return none;
    return Option<MarkedAddress<Tag, Mark>>::some(MarkedAddress<Tag, Mark>::from_checked_(address));
}

}  // namespace foundation::core
