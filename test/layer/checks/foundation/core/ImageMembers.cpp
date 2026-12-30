// The compile-time checks of foundation/core/ImageMembers.h.

#include <foundation/core/ImageMembers.h>

#include <foundation/core/Array.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>
#include <foundation/core/Region.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::image_members_self_test {

struct[[= derive_protocol{}]] Header {
    std::uint32_t size = 0;
    std::int16_t depth = 0;
    [[= pad_part{}]] FixedArray<std::uint8_t, 2> pad{};
    [[= local_part{}]] std::uint64_t address = 0;
    FixedArray<std::int32_t, 3> lanes{};
};
static_assert(encoded_size_v<Header> == 20);

// The image of a header by hand: the low byte of each word first, and no byte for the
// local part.
constexpr FixedArray<std::byte, 20> kImage{
    std::byte{4},    std::byte{3},    std::byte{2}, std::byte{1}, std::byte{0xFE}, std::byte{0xFF}, std::byte{0},
    std::byte{9},    std::byte{7},    std::byte{0}, std::byte{0}, std::byte{0},    std::byte{0xFF}, std::byte{0xFF},
    std::byte{0xFF}, std::byte{0xFF}, std::byte{0}, std::byte{1}, std::byte{0},    std::byte{0}};

// Each member comes from its own place.  The bytes of a pad part come as they are, because
// the reader judges them.
[[nodiscard]] consteval bool reads_each_member() {
    auto const [size_at, depth_at, pad_at, address_at, lanes_at] = member_indexes<Header>();
    View<std::byte const, 20> const bytes = kImage.view();
    static_assert(std::is_same_v<decltype(address_at), StaticIndex<3> const>);
    static_assert(std::is_same_v<decltype(decode_member<Header>(bytes, depth_at)), std::int16_t>);
    FixedArray<std::int32_t, 3> const lanes = decode_member<Header>(bytes, lanes_at);
    return decode_member<Header>(bytes, size_at) == 0x01020304U && decode_member<Header>(bytes, depth_at) == -2
        && decode_member<Header>(bytes, pad_at) == FixedArray<std::uint8_t, 2>{0, 9} && lanes.at(index<0>()) == 7
        && lanes.at(index<1>()) == -1 && lanes.at(index<2>()) == 256
        && member_image<Header>(bytes, lanes_at).size() == 12
        && member_image<Header>(bytes, lanes_at).at(index<0>()) == std::byte{7};
}
static_assert(reads_each_member());

// The start of an image gives each member that ends inside it.
template <class T, std::size_t Bytes, std::size_t Position>
[[nodiscard]] consteval bool can_read() {
    return requires(View<std::byte const, Bytes> bytes) { decode_member<T>(bytes, StaticIndex<Position>{}); };
}
static_assert(can_read<Header, 20, 0>() && can_read<Header, 20, 1>() && can_read<Header, 20, 2>());
static_assert(can_read<Header, 6, 1>() && !can_read<Header, 5, 1>() && !can_read<Header, 6, 2>());
static_assert(can_read<Header, 20, 4>() && !can_read<Header, 19, 4>());
// No read of a local part, of a member past the last one, or of more bytes than an image.
static_assert(!can_read<Header, 20, 3>() && !can_read<Header, 20, 5>() && !can_read<Header, 21, 0>());

// A byte string that is no value has no read as a member, and its bytes have one.
struct[[= derive_protocol{}]] Flagged {
    bool is_set = false;
    std::uint8_t count = 0;
};
static_assert(!can_read<Flagged, 2, 0>() && can_read<Flagged, 2, 1>());
static_assert(requires(View<std::byte const, 2> bytes) { member_image<Flagged>(bytes, index<0>()); });

// The members of a base class have no index here, so a class with one has no walk.
struct[[= derive_protocol{}]] Derived : Flagged {
    std::uint8_t kind = 0;
};
static_assert(MemberwiseDecodable<Flagged> && !MemberwiseDecodable<Derived> && !MemberwiseDecodable<std::uint32_t>);

}  // namespace foundation::core::detail::image_members_self_test
