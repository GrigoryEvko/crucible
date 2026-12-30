// The compile-time checks of foundation/core/Protocol.h.

#include <foundation/core/Protocol.h>

#include <foundation/core/Domain.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::core {

namespace detail::protocol_checks {

enum class Kind : std::uint8_t {
    first,
    second,
};

struct[[= derive_protocol{}]] Leaves {
    std::uint16_t word = 0;
    Kind kind = Kind::first;
    bool flag = false;
    double scale = 0.0;
};

// A class with no annotation takes no part in the image, also when its own
// operators exist.
struct Unmarked {
    std::uint32_t word = 0;
    friend constexpr bool operator==(Unmarked, Unmarked) noexcept = default;
};

// A local part has no place in the image, so its type needs no image.
// test_core_protocol holds a local part of a pointer.
struct[[= derive_protocol{}]] HoldsLocalPart {
    std::uint32_t word = 0;
    [[= local_part{}]] Unmarked handle{};
};

// A union and a bit-field have no image.  The fixtures of the family hold a
// pointer.
union Either {
    int whole;
    float part;
};

struct[[= derive_protocol{}]] HoldsUnion {
    Either either{};
};

struct[[= derive_protocol{}]] HoldsBitField {
    std::uint32_t flag : 1 = 0;
};

struct[[= derive_protocol{}]] HoldsUnmarked {
    Unmarked unmarked{};
};

// A const member and a class whose values only its constructors make are
// refused by decode, and not by encode.
struct[[= derive_protocol{}]] HoldsConst {
    std::uint32_t const word = 0;
};

class[[= derive_protocol{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] Sealed {
public:
    constexpr Sealed() noexcept = default;

private:
    std::uint32_t word_ = 0;
};

static_assert(Encodable<Leaves> && Decodable<Leaves>);
static_assert(encoded_size_v<Leaves> == 2 + 1 + 1 + 8);
static_assert(Encodable<HoldsLocalPart> && Decodable<HoldsLocalPart> && encoded_size_v<HoldsLocalPart> == 4);
static_assert(!Encodable<HoldsUnion> && !Encodable<HoldsBitField>);
static_assert(!Encodable<HoldsUnmarked> && !Encodable<Unmarked> && !Encodable<int>);
static_assert(Encodable<HoldsConst> && !Decodable<HoldsConst>);
static_assert(Encodable<Sealed> && !Decodable<Sealed>);

// A FixedArray part takes the bytes of its elements.  test_core_protocol
// compares it with a C array part.
struct[[= derive_protocol{}]] HoldsFixedArray {
    FixedArray<std::uint32_t, 3> lanes{};
};

static_assert(encoded_size_v<HoldsFixedArray> == 12);

// The image is little-endian and holds no padding byte, also in a constant
// evaluation.
[[nodiscard]] consteval bool writes_the_image() {
    Leaves leaves{};
    leaves.word = 0x0102;
    leaves.kind = Kind::second;
    leaves.flag = true;
    leaves.scale = -0.0;
    FixedArray<std::byte, encoded_size_v<Leaves>> const image = build_fixed_array<std::byte, encoded_size_v<Leaves>>(
        [&leaves](auto run) noexcept { encode(leaves, std::move(run)); });
    return image.at(index<0>()) == std::byte{0x02} && image.at(index<1>()) == std::byte{0x01}
        && image.at(index<2>()) == std::byte{1} && image.at(index<3>()) == std::byte{1}
        && image.at(index<4>()) == std::byte{0} && image.at(index<11>()) == std::byte{0x80};
}
static_assert(writes_the_image());

// decode inverts encode, and refuses a bool byte past 1 at its offset.
[[nodiscard]] consteval bool reads_the_image() {
    Leaves leaves{};
    leaves.word = 7;
    leaves.kind = Kind::second;
    leaves.scale = 2.5;
    FixedArray<std::byte, encoded_size_v<Leaves>> image = build_fixed_array<std::byte, encoded_size_v<Leaves>>(
        [&leaves](auto run) noexcept { encode(leaves, std::move(run)); });
    FixedArray<std::byte, encoded_size_v<Leaves>> const& read = image;
    bool const is_back = decode<Leaves>(read.view())
                             .match([&leaves](Leaves back) noexcept { return equal(back, leaves); },
                                    [](DecodeFault) noexcept { return false; });
    image.set(index<3>(), std::byte{2});
    bool const is_refused =
        decode<Leaves>(read.view())
            .match([](Leaves) noexcept { return false; },
                   [](DecodeFault fault) noexcept { return fault == DecodeFault{DecodeRefusal::bool_byte, 3}; });
    return is_back && is_refused;
}
static_assert(reads_the_image());

// The hash is a function of the value alone, so a constant evaluation gives
// the value that each target gives.  A local part takes no part in it.
[[nodiscard]] consteval bool hash_skips_the_local_part() {
    HoldsLocalPart with_handle{};
    with_handle.handle = Unmarked{7};
    return hash(with_handle) == hash(HoldsLocalPart{}) && !equal(with_handle, HoldsLocalPart{});
}
static_assert(hash_skips_the_local_part());
static_assert(hash(Leaves{}) != hash(Leaves{.word = 1}));

// A plain char hashes by its bits as a value with no sign, so its hash is
// the hash of the unsigned char of the same bits on each target.
struct[[= derive_protocol{}]] HoldsChar {
    char letter = 0;
};

struct[[= derive_protocol{}]] HoldsByte {
    unsigned char letter = 0;
};

static_assert(hash(HoldsChar{static_cast<char>(-1)}).raw() == hash(HoldsByte{0xFF}).raw());

// Each instance of a class template with the annotation carries it.  An
// instance folds as a plain class with the same parts, and an instance with
// a pointer part has no image.
template <class Part>
struct[[= derive_protocol{}]] HoldsPart {
    Part part{};
};

static_assert(Encodable<HoldsPart<std::uint32_t>> && Decodable<HoldsPart<std::uint32_t>>);
static_assert(encoded_size_v<HoldsPart<std::uint32_t>> == 4);
static_assert(hash(HoldsPart<unsigned char>{0xFF}).raw() == hash(HoldsByte{0xFF}).raw());
static_assert(!Encodable<HoldsPart<int const*>>);

// A sum takes one tag byte and room for its largest alternative.  A sum with
// an alternative that has no image has no image.  decode of a sum needs a
// default constructor with no throw and a decode for each alternative.
struct[[= derive_protocol{}]] HoldsSums {
    Option<std::uint32_t> maybe{};
    Result<std::uint16_t, Kind> outcome{std::uint16_t{0}};
    OneOf<std::uint8_t, Leaves> either{std::uint8_t{0}};
};

struct[[= derive_protocol{}]] NoDefault {
    constexpr explicit NoDefault(std::uint32_t value) noexcept : word{value} {}
    std::uint32_t word = 0;
};

static_assert(Encodable<HoldsSums> && Decodable<HoldsSums>);
static_assert(encoded_size_v<HoldsSums> == (1 + 4) + (1 + 2) + (1 + encoded_size_v<Leaves>));
static_assert(!Encodable<HoldsPart<Option<Unmarked>>> && !Encodable<HoldsPart<OneOf<std::uint8_t, Unmarked>>>);
static_assert(Encodable<HoldsPart<Option<NoDefault>>> && !Decodable<HoldsPart<Option<NoDefault>>>);
static_assert(Encodable<HoldsPart<Option<Sealed>>> && !Decodable<HoldsPart<Option<Sealed>>>);

// The image of a sum is its tag and its active alternative, also in a
// constant evaluation.  decode gives the sum back and refuses a tag of no
// alternative at the offset of the tag.
[[nodiscard]] consteval bool reads_the_sums() {
    HoldsSums sums{};
    sums.maybe = Option<std::uint32_t>::some(std::uint32_t{7});
    sums.outcome = Result<std::uint16_t, Kind>{Err<Kind>{Kind::second}};
    sums.either = OneOf<std::uint8_t, Leaves>{Leaves{.word = 3}};
    FixedArray<std::byte, encoded_size_v<HoldsSums>> image = build_fixed_array<std::byte, encoded_size_v<HoldsSums>>(
        [&sums](auto run) noexcept { encode(sums, std::move(run)); });
    FixedArray<std::byte, encoded_size_v<HoldsSums>> const& read = image;
    bool const is_back = decode<HoldsSums>(read.view())
                             .match([&sums](HoldsSums back) noexcept { return equal(back, sums); },
                                    [](DecodeFault) noexcept { return false; });
    bool const has_tags = image.at(index<0>()) == std::byte{1} && image.at(index<5>()) == std::byte{1}
                       && image.at(index<6>()) == std::byte{1} && image.at(index<8>()) == std::byte{1};
    image.set(index<8>(), std::byte{2});
    bool const is_refused =
        decode<HoldsSums>(read.view())
            .match([](HoldsSums) noexcept { return false; },
                   [](DecodeFault fault) noexcept { return fault == DecodeFault{DecodeRefusal::sum_tag, 8}; });
    return is_back && has_tags && is_refused && hash(sums) != hash(HoldsSums{});
}
static_assert(reads_the_sums());

// A bounded list takes its count in the smallest width that holds its
// capacity, and room for each element.  A list of elements with no image has
// no image, and an element with no default constructor gives no decode.  An
// image of more than max_image_bytes bytes has no image.
struct[[= derive_protocol{}]] HoldsLists {
    FixedList<std::uint16_t, 3> words{};
    FixedText<300> name{};
};

static_assert(Encodable<HoldsLists> && Decodable<HoldsLists>);
static_assert(encoded_size_v<HoldsLists> == (1 + 3 * 2) + (2 + 300));
static_assert(!Encodable<HoldsPart<FixedList<Unmarked, 2>>>);
static_assert(Encodable<HoldsPart<FixedList<NoDefault, 2>>> && !Decodable<HoldsPart<FixedList<NoDefault, 2>>>);
static_assert(Encodable<HoldsPart<FixedText<0xFFFFFFFB>>>
              && encoded_size_v<HoldsPart<FixedText<0xFFFFFFFB>>> == 0xFFFFFFFF);
static_assert(!Encodable<HoldsPart<FixedText<0x100000000>>>);

// The image of a list is its count, its elements and zero bytes, also in a
// constant evaluation.  decode gives the lists back, and refuses a count
// above the capacity and a byte of a room past the count.
[[nodiscard]] consteval bool reads_the_lists() {
    HoldsLists lists{};
    bool const is_built =
        lists.words.append(std::uint16_t{0x0102}).is_ok() && lists.name.append(TextView{"ab"}).is_ok();
    FixedArray<std::byte, encoded_size_v<HoldsLists>> image = build_fixed_array<std::byte, encoded_size_v<HoldsLists>>(
        [&lists](auto run) noexcept { encode(lists, std::move(run)); });
    FixedArray<std::byte, encoded_size_v<HoldsLists>> const& read = image;
    bool const is_back = decode<HoldsLists>(read.view())
                             .match([&lists](HoldsLists back) noexcept { return equal(back, lists); },
                                    [](DecodeFault) noexcept { return false; });
    bool const has_counts = image.at(index<0>()) == std::byte{1} && image.at(index<1>()) == std::byte{0x02}
                         && image.at(index<7>()) == std::byte{2} && image.at(index<8>()) == std::byte{0}
                         && image.at(index<9>()) == std::byte{'a'} && image.at(index<11>()) == std::byte{0};
    image.set(index<0>(), std::byte{4});
    bool const is_count_refused =
        decode<HoldsLists>(read.view())
            .match([](HoldsLists) noexcept { return false; },
                   [](DecodeFault fault) noexcept { return fault == DecodeFault{DecodeRefusal::list_count, 0}; });
    image.set(index<0>(), std::byte{1});
    image.set(index<4>(), std::byte{1});
    bool const is_tail_refused =
        decode<HoldsLists>(read.view())
            .match([](HoldsLists) noexcept { return false; },
                   [](DecodeFault fault) noexcept { return fault == DecodeFault{DecodeRefusal::tail_byte, 3}; });
    return is_built && is_back && has_counts && is_count_refused && is_tail_refused
        && hash(lists) != hash(HoldsLists{});
}
static_assert(reads_the_lists());

// hash_image of the image of a value is the hash of the value: for an image
// of less than one block, of more blocks with a part block at the end, of a
// sum, and of a bounded list.
template <class T>
[[nodiscard]] consteval bool hashes_the_image(T const& value) {
    FixedArray<std::byte, encoded_size_v<T>> const image =
        build_fixed_array<std::byte, encoded_size_v<T>>([&value](auto run) noexcept { encode(value, std::move(run)); });
    return hash_image(image.view()).raw() == hash(value).raw();
}
static_assert(hashes_the_image(Leaves{.word = 0x0102, .kind = Kind::second, .flag = true, .scale = -2.5}));
static_assert(hashes_the_image(HoldsFixedArray{.lanes = {7, 8, 9}}));
static_assert(hashes_the_image(HoldsSums{}) && hashes_the_image(HoldsLists{}));

// The image of a leaf is its bytes, so hash_image of them is the hash of the
// leaf.
template <class Leaf>
[[nodiscard]] consteval bool hashes_the_leaf(Leaf value) {
    FixedArray<std::byte, sizeof(Leaf)> const image = bit_cast<FixedArray<std::byte, sizeof(Leaf)>>(value);
    return hash_image(image.view()).raw() == hash(value).raw();
}
static_assert(hashes_the_leaf(std::int32_t{-7}) && hashes_the_leaf(0.75) && hashes_the_leaf(true));

// A class with a heap part has an image of run-time size, and no image of
// fixed size.  The element of a HeapArray has an image of one byte or more.
// A sum and a bounded list of a heap part have no image.  decode needs a
// default constructor with no throw for each element and for the class.
struct[[= derive_protocol{}]] Empty {};

struct[[= derive_protocol{}]] HoldsText {
    HeapText text = freeze(mint_grow_text(0));
};

struct[[= derive_protocol{}]] HoldsHeapClass {
    HoldsPart<HeapArray<std::uint8_t>> inner{};
    std::uint8_t tail = 0;
};

static_assert(HeapEncodable<HoldsPart<HeapArray<std::uint32_t>>> && HeapDecodable<HoldsPart<HeapArray<std::uint32_t>>>);
static_assert(!Encodable<HoldsPart<HeapArray<std::uint32_t>>> && !HeapEncodable<Leaves>);
static_assert(HeapEncodable<HoldsText> && HeapDecodable<HoldsText>);
static_assert(HeapEncodable<HoldsHeapClass> && HeapDecodable<HoldsHeapClass>);
static_assert(!HeapEncodable<HoldsPart<HeapArray<Unmarked>>> && !HeapEncodable<HoldsPart<HeapArray<Empty>>>);
static_assert(HeapEncodable<HoldsPart<HeapArray<NoDefault>>> && !HeapDecodable<HoldsPart<HeapArray<NoDefault>>>);
static_assert(!HeapEncodable<HoldsPart<Option<HeapArray<std::uint8_t>>>>
              && !Encodable<HoldsPart<Option<HeapArray<std::uint8_t>>>>);

// A decode assigns each heap part.  So a part with the word UntilReplaced has a decode,
// and a part with the word WithHolder has an image and no decode.
template <class Place>
struct[[= derive_protocol{}]] HoldsTextOf {
    HeapTextOf<Place> text = freeze(mint_grow_text(0));
};
static_assert(HeapDecodable<HoldsPart<HeapArray<std::uint32_t, UntilReplaced, 64>>>
              && HeapDecodable<HoldsTextOf<UntilReplaced>>);
static_assert(HeapEncodable<HoldsPart<HeapArray<std::uint32_t, WithHolder>>>
              && !HeapDecodable<HoldsPart<HeapArray<std::uint32_t, WithHolder>>>);
static_assert(HeapEncodable<HoldsTextOf<WithHolder>> && !HeapDecodable<HoldsTextOf<WithHolder>>);

// The proofs over the images of two bytes (foundation/core/Domain.h).  An
// image of two bytes comes from outside, so decode must give a value exactly
// for each image that the rules of the header comment admit, and the fault
// of the first part that holds no value for each other image.  A decode
// costs about 0.7 M instructions and an encode about 12 M in a constant
// evaluation, so test/foundation/test_core_protocol.cpp walks each of the
// 65536 images of each type at run time, with the twins of these oracles.
// The check file reads each image with one byte of each value and a fixed
// second byte, and encodes the edges.
using MaybeByte = HoldsPart<Option<std::uint8_t>>;

struct[[= derive_protocol{}]] FlagAndByte {
    bool flag = false;
    std::uint8_t value = 0;
};

// An enumeration over bool with no enumerator.  Its byte is 0 or 1 too.
enum class NamelessFlag : bool {
};
struct[[= derive_protocol{}]] NamelessAndByte {
    NamelessFlag flag{};
    std::uint8_t value = 0;
};

// A closed enumeration with a sparse set of values, so decode reads it
// with the binary search of names_enumerator.
enum class Wide : std::uint16_t {
    zero = 0,
    one = 1,
    low_top = 0x00FF,
    high_low = 0x0100,
    middle = 0x7FFF,
    top = 0xFFFF,
};

static_assert(encoded_size_v<MaybeByte> == 2 && encoded_size_v<FlagAndByte> == 2
              && encoded_size_v<HoldsPart<Wide>> == 2);

[[nodiscard]] consteval FixedArray<std::byte, 2> image_of(std::uint8_t low, std::uint8_t high) noexcept {
    FixedArray<std::byte, 2> image{};
    image.set(index<0>(), static_cast<std::byte>(low));
    image.set(index<1>(), static_cast<std::byte>(high));
    return image;
}

// A tag of 0 gives none and needs a zero payload byte, a tag of 1 gives
// the payload, and each other tag names no alternative.
[[nodiscard]] consteval bool reads_maybe_byte(std::uint8_t tag, std::uint8_t payload) noexcept {
    FixedArray<std::byte, 2> const image = image_of(tag, payload);
    return decode<MaybeByte>(image.view())
        .match(
            [tag, payload](MaybeByte value) noexcept {
                if (tag == 0) return payload == 0 && value.part.is_none();
                return tag == 1 && value.part == Option<std::uint8_t>::some(payload);
            },
            [tag, payload](DecodeFault fault) noexcept {
                if (tag > 1) return fault == DecodeFault{DecodeRefusal::sum_tag, 0};
                return tag == 0 && payload != 0 && fault == DecodeFault{DecodeRefusal::tail_byte, 1};
            });
}

// The bool byte is 0 or 1, and each value byte is a value.
[[nodiscard]] consteval bool reads_flag_and_byte(std::uint8_t flag, std::uint8_t byte) noexcept {
    FixedArray<std::byte, 2> const image = image_of(flag, byte);
    return decode<FlagAndByte>(image.view())
        .match(
            [flag, byte](FlagAndByte value) noexcept {
                return flag <= 1 && value.flag == (flag == 1) && value.value == byte;
            },
            [flag](DecodeFault fault) noexcept {
                return flag > 1 && fault == DecodeFault{DecodeRefusal::bool_byte, 0};
            });
}

[[nodiscard]] consteval bool reads_nameless_flag(std::uint8_t flag) noexcept {
    FixedArray<std::byte, 2> const image = image_of(flag, 0x5A);
    return decode<NamelessAndByte>(image.view())
        .match([flag](NamelessAndByte value) noexcept { return flag <= 1 && value.flag == NamelessFlag{flag == 1}; },
               [flag](DecodeFault fault) noexcept {
                   return flag > 1 && fault == DecodeFault{DecodeRefusal::bool_byte, 0};
               });
}

// The word of the image, low byte first, names an enumerator or is refused.
[[nodiscard]] consteval bool names_wide(std::uint16_t word) noexcept {
    return word == 0 || word == 1 || word == 0x00FF || word == 0x0100 || word == 0x7FFF || word == 0xFFFF;
}

[[nodiscard]] consteval bool reads_wide(std::uint8_t low, std::uint8_t high) noexcept {
    FixedArray<std::byte, 2> const image = image_of(low, high);
    auto const word = static_cast<std::uint16_t>(low | (high << 8));
    return decode<HoldsPart<Wide>>(image.view())
        .match(
            [word](HoldsPart<Wide> value) noexcept {
                return names_wide(word) && static_cast<std::uint16_t>(value.part) == word;
            },
            [word](DecodeFault fault) noexcept {
                return !names_wide(word) && fault == DecodeFault{DecodeRefusal::enumerator, 0};
            });
}

inline constexpr auto reads_each_byte_image = [](std::uint8_t byte) noexcept {
    return reads_maybe_byte(byte, 0) && reads_maybe_byte(0, byte) && reads_maybe_byte(1, byte)
        && reads_maybe_byte(2, byte) && reads_flag_and_byte(byte, 0x5A) && reads_flag_and_byte(0, byte)
        && reads_nameless_flag(byte) && reads_flag_and_byte(1, byte) && reads_wide(byte, 0) && reads_wide(0, byte)
        && reads_wide(byte, 0xFF) && reads_wide(0xFF, byte) && reads_wide(byte, 0x7F);
};
constexpr auto each_byte_image = for_each_value<std::uint8_t, reads_each_byte_image>();
static_assert(each_byte_image.holds(), each_byte_image.report());

// encode of a value gives the one image that decode reads to it.
template <class T>
[[nodiscard]] consteval bool encodes_to(T const& value, std::uint8_t low, std::uint8_t high) noexcept {
    FixedArray<std::byte, 2> const image =
        build_fixed_array<std::byte, 2>([&value](auto run) noexcept { encode(value, std::move(run)); });
    return image == image_of(low, high);
}
static_assert(encodes_to(MaybeByte{}, 0, 0)
              && encodes_to(MaybeByte{Option<std::uint8_t>::some(std::uint8_t{0})}, 1, 0));
static_assert(encodes_to(MaybeByte{Option<std::uint8_t>::some(std::uint8_t{0xFF})}, 1, 0xFF));
static_assert(encodes_to(FlagAndByte{}, 0, 0) && encodes_to(FlagAndByte{true, 0xFF}, 1, 0xFF));
static_assert(encodes_to(HoldsPart<Wide>{Wide::low_top}, 0xFF, 0) && encodes_to(HoldsPart<Wide>{Wide::high_low}, 0, 1));
static_assert(encodes_to(HoldsPart<Wide>{Wide::middle}, 0xFF, 0x7F)
              && encodes_to(HoldsPart<Wide>{Wide::top}, 0xFF, 0xFF));

}  // namespace detail::protocol_checks

}  // namespace foundation::core
