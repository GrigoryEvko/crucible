// The compile-time checks of foundation/reflect/NamedBytes.h.

#include <foundation/reflect/NamedBytes.h>

#include <foundation/ByteSeal.h>
#include <foundation/Quarantine.h>

#include <cstdint>

namespace foundation::reflect::named_bytes_checks {

// Each byte is a byte of a member, and each member has an initializer.
struct Packed {
    std::uint64_t word = 0;
    std::uint32_t low = 0;
    std::uint32_t high = 0;
};
static_assert(NamedBytes<Packed>);

// The tail padding of a record names no member.
struct TailPadded {
    std::uint64_t word = 0;
    std::uint32_t low = 0;
};
static_assert(!names_each_byte<TailPadded>() && !NamedBytes<TailPadded>);

// The padding between two members names no member.
struct InnerPadded {
    std::uint8_t tag = 0;
    std::uint64_t word = 0;
};
static_assert(!names_each_byte<InnerPadded>());

// A named member in place of the padding names each byte, also a private
// member.
class NamedPadding {
    std::uint8_t tag_ = 0;
    std::uint8_t padding_byte_ = 0;
    std::uint16_t padding_half_ = 0;
    std::uint32_t padding_word_ = 0;
    std::uint64_t word_ = 0;
};
static_assert(NamedBytes<NamedPadding>);

// A seal that shares its place with the word takes no byte.
struct Sealed {
    std::uint64_t word = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal{};
};
static_assert(NamedBytes<Sealed>);

// A member with no initializer breaks the second half of the gate.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[member-with-no-value](open-field): the gate must refuse a member with no initializer, so this class has one, and no code builds an object of it")
struct Uninitialized {
    std::uint64_t word;
    std::uint64_t other = 0;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
static_assert(names_each_byte<Uninitialized>() && !initializes_each_member<Uninitialized>());
static_assert(!NamedBytes<Uninitialized>);

// A base, a bit-field and a scalar are no record of the gate.
struct WithBase : Packed {
    std::uint64_t extra = 0;
};
struct WithBits {
    std::uint32_t low : 16 = 0;
    std::uint32_t high : 16 = 0;
};
static_assert(!NamedBytes<WithBase> && !NamedBytes<WithBits> && !NamedBytes<int>);

}  // namespace foundation::reflect::named_bytes_checks
