#pragma once

// The members of a class, each read alone from an image of the class.
//
//   member_indexes<T>()             a Record of the StaticIndex of each member
//                                   of T, in the order of the declarations
//   member_image<T>(bytes, index)   the bytes of the member of T at the index, such
//                                   as an array of which a reader takes a part
//   decode_member<T>(bytes, index)  the member of T at the index, from its place
//                                   in the image
//
// decode of foundation/core/Protocol.h builds a whole T.  A reader that needs no T
// reads each member at the place where it uses the value.  Then each member is one
// load, and no copy of the object stands in memory.
//
// Each member
//   auto const [size_at, count_at] = member_indexes<Header>();
//   A binding names each member of the class.  A member that a person adds stops the
//   build at the binding, until the reader has a name for it.  The names go by
//   position, so a test with an image of literal bytes holds the order.
//
// Prefix
//   The bytes can be the start of an image, such as a record of an earlier format,
//   which ends before the members of today.  A read of a member past the bytes does
//   not compile.
//
// The class has no base class, and a member that the image does not hold (local_part)
// has no read.  Each byte string is a value of the member (BitValid), so a read cannot
// fail.  The reader judges the values, and also the bytes of a pad part.

#include <foundation/core/Equatable.h>
#include <foundation/core/Index.h>
#include <foundation/core/Protocol.h>
#include <foundation/core/Record.h>
#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>

#include <cstddef>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail {

template <class T, std::size_t Position>
using member_at_t = std::remove_cv_t<typename[:member_type_at(^^T, Position):]>;

// True when bytes of the count Bytes hold the whole member at Position of the image of a T.
template <class T, std::size_t Position, std::size_t Bytes>
[[nodiscard]] consteval bool holds_member_at_() {
    if constexpr (Position >= member_count(^^T) || Bytes > encoded_size_v<T>) {
        return false;
    } else if constexpr (member_carries_at(^^T, Position, ^^local_part)) {
        return false;
    } else {
        return member_image_offset_at(^^T, Position) + image_bytes_at(member_type_at(^^T, Position)) <= Bytes;
    }
}

}  // namespace detail

// A class whose members a reader can take one by one from an image.
template <class T>
concept MemberwiseDecodable = std::is_class_v<T> && Decodable<T> && detail::base_count(^^T) == 0;

// The index of each member of T, in the order of the declarations.
template <MemberwiseDecodable T>
[[nodiscard]] consteval auto member_indexes() noexcept {
    return []<std::size_t... Positions>(std::index_sequence<Positions...> /*positions*/) noexcept {
        return Record<StaticIndex<Positions>...>{index<Positions>()...};
    }(std::make_index_sequence<detail::member_count(^^T)>{});
}

// The bytes of the member of T at Position, in the bytes of an image or of the start of
// one.  Constant time.
template <MemberwiseDecodable T, std::size_t Bytes, std::size_t Position>
    requires(detail::holds_member_at_<T, Position, Bytes>())
[[nodiscard, gnu::always_inline]] constexpr auto member_image(View<std::byte const, Bytes> bytes,
                                                              StaticIndex<Position> /*position*/) noexcept {
    return bytes.template window_at<detail::member_image_offset_at(^^T, Position),
                                    detail::image_bytes_at(detail::member_type_at(^^T, Position))>();
}

// The member of T at Position, from the bytes of an image or of the start of one.
// Complexity: one read of the member.
template <MemberwiseDecodable T, std::size_t Bytes, std::size_t Position>
    requires(detail::holds_member_at_<T, Position, Bytes>()) && BitValid<detail::member_at_t<T, Position>>
[[nodiscard, gnu::always_inline]] constexpr detail::member_at_t<T, Position>
decode_member(View<std::byte const, Bytes> bytes, StaticIndex<Position> position) noexcept {
    detail::member_at_t<T, Position> member{};
    DecodeFault fault{DecodeRefusal::bool_byte, 0};
    // Each byte string is a value of the member, so the read has no fault.
    static_cast<void>(
        detail::decode_part_(member, first_of_(detail::BaseLayerRead{}, member_image<T>(bytes, position)), 0, fault));
    return member;
}

}  // namespace foundation::core
