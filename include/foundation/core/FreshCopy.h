#pragma once

// The copy of one value that its caller can have built a moment before.
//
//   detail::copy_fresh_value_(to, value)   the bytes of value, for a store into a cell of
//                                          a ring
//
// Wait of a wide load
//   A caller often builds a value member by member and then pushes it.  The stores of the
//   members still stand in the store queue of the core.  A load gets its bytes from that
//   queue only when one store holds each of them.  So one wide load of the value waits
//   until its stores reach the cache, and they stand behind the stores of the pushes
//   before it.  On an EPYC 9754 a push of 32 bytes took 3 times as long with such a load.
//
// Loads
//   Reflection gives the offset and the width of each scalar part of the type at compile
//   time, through nested classes, bases and arrays.  Each part loads with its own width, so
//   one store of the caller holds its bytes.  A value that the caller holds in registers
//   needs no load at all.
//   Elements of an array that are smaller than 4 bytes load in words, because a load for
//   each byte costs more than a rare wait.
//
// Stores
//   The parts join in registers before the store, because each store takes a place of the
//   store queue, and that queue limits a stream of pushes.  A value of less than 64 bytes
//   takes one store for each 16 bytes.  A value of 64 bytes or more takes one for each word.
//   On an EPYC 9754, single pushes into fixy/concurrent/SpscRing.h of values of 24 to 64
//   bytes run at 2.3 to 5.2 times the rate of the wide load, when the compiler keeps the
//   value in memory.  When it holds the parts in registers, there is no wait, and the lowest
//   row is a visit of 24 bytes with 0.89.  A value that lies in memory for a long time keeps
//   0.97 to 1.11 of its rate.  One store for each word lost up to a third of that rate at 16
//   and 24 bytes, and pairs lost up to 9 % at 64 bytes.
//
// Types with no such copy
//   These values copy as the compiler likes:
//     - A value that holds a union or a class with a bit-field.  Such a part does not tell
//       which bytes a caller stored.
//     - A value that holds the tag of a sum, such as an Option.  Only a constructor of the
//       sum writes that tag, so no copy of bytes writes it (holds_sum_tag_v of
//       foundation/core/CopyElement.h).
//     - A value with padding, which is in no part.
//     - A value with one part, and a value of more than fresh_copy_bytes bytes.
//   A push of such a value that its caller built right before can wait as above.
//
// A batch copies items that lie in memory, and it takes the wide copies of
// foundation/core/MemoryRuns.h.

#include <foundation/core/CopyElement.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/MemoryForms.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>
#include <meta>

namespace foundation::core::detail {

// The most bytes of a value that copies part by part.
inline constexpr std::size_t fresh_copy_bytes = 128;

// The parts of a value of at most fresh_copy_bytes bytes: the width of the part that starts
// at each byte, or zero for a byte inside a part.
struct FreshParts final {
    std::size_t width_at[fresh_copy_bytes]{};
    std::size_t count = 0;
    // The bytes of all the parts.  Padding is in no part.
    std::size_t covered = 0;
    // False when a part of the type does not tell which bytes a caller stored.
    bool is_told = true;

    consteval void add(std::size_t offset, std::size_t width) {
        width_at[offset] = width;
        ++count;
        covered += width;
    }
    // Words over a range whose parts do not tell more: the widest word that fits at each
    // place and is a multiple of its own width away from the start of the value.
    consteval void add_words(std::size_t offset, std::size_t bytes) {
        while (bytes != 0) {
            std::size_t width = 8;
            while (offset % width != 0 || width > bytes)
                width /= 2;
            add(offset, width);
            offset += width;
            bytes -= width;
        }
    }
};

// True when the members of a class or a union are the parts that a caller stores (the types
// with no such copy).  Linear in the members.
[[nodiscard]] consteval bool tells_fresh_parts_(std::meta::info type) {
    if (std::meta::is_union_type(type)) return false;
    std::size_t const members = member_count(type);
    for (std::size_t index = 0; index < members; ++index)
        if (member_is_bit_field_at(type, index)) return false;
    return true;
}

// Lists the parts of one type from offset on.  Linear in the parts of the type.
consteval void list_fresh_parts_(FreshParts& parts, std::meta::info spelled, std::size_t offset) {
    std::meta::info const type = std::meta::remove_cv(std::meta::dealias(spelled));
    std::size_t const bytes = std::meta::size_of(type);
    if (std::meta::is_bounded_array_type(type)) {
        std::meta::info const element = std::meta::remove_extent(type);
        std::size_t const width = std::meta::size_of(element);
        if (width < 4) return parts.add_words(offset, bytes);
        for (std::size_t at = 0; at < bytes; at += width)
            list_fresh_parts_(parts, element, offset + at);
        return;
    }
    if (!std::meta::is_class_type(type) && !std::meta::is_union_type(type)) return parts.add_words(offset, bytes);
    if (!tells_fresh_parts_(type)) {
        parts.is_told = false;
        return;
    }
    std::size_t const members = member_count(type);
    std::size_t const bases = base_count(type);
    for (std::size_t index = 0; index < bases; ++index)
        if (!is_empty_base_at(type, index))
            list_fresh_parts_(parts, base_type_at(type, index), offset + base_offset_at(type, index));
    for (std::size_t index = 0; index < members; ++index) {
        std::meta::info const part = member_type_at(type, index);
        if (std::meta::is_class_type(part) && std::meta::is_empty_type(part)) continue;
        list_fresh_parts_(parts, part, offset + member_offset_at(type, index));
    }
}

template <class T>
[[nodiscard]] consteval FreshParts fresh_parts_of_() {
    FreshParts parts{};
    list_fresh_parts_(parts, ^^T, 0);
    return parts;
}
template <class T>
inline constexpr FreshParts fresh_parts_v = fresh_parts_of_<T>();

// The parts from Offset on inside one word of Bytes bytes, each at its place in the word.
// The empty asm statement hides a part from GCC, which else joins the loads of two
// neighbors into one wide load.
template <class T, std::size_t Start, std::size_t Bytes, std::size_t Offset = 0>
[[nodiscard, gnu::always_inline]] inline std::uint64_t join_fresh_parts_(std::byte const* from) noexcept {
    constexpr std::size_t width = fresh_parts_v<T>.width_at[Start + Offset];
    static_assert(width != 0 && Offset + width <= Bytes, "copy_fresh_value_: a part of the value crosses a word");
    std::uint64_t part = ::foundation::os::load_word<width>(from + Start + Offset);
    __asm__("" : "+r"(part));
    if constexpr (Offset + width == Bytes) {
        return part << 8 * Offset;
    } else {
        return part << 8 * Offset | join_fresh_parts_<T, Start, Bytes, Offset + width>(from);
    }
}

// Two words in one vector register, with one load for each part.  The empty asm statement
// hides the first word, so GCC joins no two loads into one load of the pair.
typedef std::uint64_t FreshPair __attribute__((vector_size(16)));
[[gnu::always_inline]] inline void hide_fresh_pair_(FreshPair& pair) noexcept {
#if defined(__x86_64__)
    __asm__("" : "+x"(pair));
#else
    __asm__("" : "+w"(pair));
#endif
}
template <class T, std::size_t Start>
[[nodiscard, gnu::always_inline]] inline std::uint64_t load_fresh_word_(std::byte const* from) noexcept {
    if constexpr (fresh_parts_v<T>.width_at[Start] == 8) {
        return ::foundation::os::load_word<8>(from + Start);
    } else {
        return join_fresh_parts_<T, Start, 8>(from);
    }
}
template <class T, std::size_t Start>
[[nodiscard, gnu::always_inline]] inline FreshPair join_fresh_pair_(std::byte const* from) noexcept {
    FreshPair pair{load_fresh_word_<T, Start>(from), 0};
    hide_fresh_pair_(pair);
    pair[1] = load_fresh_word_<T, Start + 8>(from);
    hide_fresh_pair_(pair);
    return pair;
}

// The value from Start on: one store for two words, or one for each word of a value of a
// whole line (the stores).  The last store can have 8, 4, 2 or 1 bytes.
template <class T, std::size_t Start>
[[gnu::always_inline]] inline void copy_fresh_words_(std::byte* to, std::byte const* from) noexcept {
    namespace memory = ::foundation::os::detail;
    if constexpr (Start < sizeof(T)) {
        constexpr std::size_t left = sizeof(T) - Start;
        if constexpr (left >= 16 && sizeof(T) < 64) {
            memory::store_unit_<16>(memory::bytes_of_run_(to + Start), join_fresh_pair_<T, Start>(from));
            copy_fresh_words_<T, Start + 16>(to, from);
        } else {
            constexpr std::size_t bytes = left >= 8 ? 8 : left >= 4 ? 4 : left >= 2 ? 2 : 1;
            using Word = typename memory::WordOfWidth<bytes>::type;
            ::foundation::os::store_word<bytes>(to + Start,
                                                static_cast<Word>(join_fresh_parts_<T, Start, bytes>(from)));
            copy_fresh_words_<T, Start + bytes>(to, from);
        }
    }
}

// True for a value that copies part by part.
template <class T>
[[nodiscard]] consteval bool has_fresh_parts_() {
    if constexpr (sizeof(T) <= fresh_copy_bytes && !holds_sum_tag_v<T>) {
        constexpr FreshParts parts = fresh_parts_v<T>;
        return parts.is_told && parts.count > 1 && parts.covered == sizeof(T);
    } else {
        return false;
    }
}

// Copies value into the bytes of a cell at to, which share no byte with it.  Storage that
// names its cells by their bytes calls it, such as foundation/core/StreamLines.h.  T holds no
// tag of a sum, because only a constructor of the sum writes that tag.
template <class T>
    requires(!holds_sum_tag_v<T>)
[[gnu::always_inline]] inline void copy_fresh_bytes_(unsigned char* to, T const& value) noexcept {
    void const* const source = __builtin_addressof(value);
    if constexpr (has_fresh_parts_<T>()) {
        void* const target = to;
        copy_fresh_words_<T, 0>(static_cast<std::byte*>(target), static_cast<std::byte const*>(source));
    } else {
        ::foundation::os::copy_fixed<sizeof(T), ::foundation::os::RunRelation::apart>(
            to, static_cast<unsigned char const*>(source));
    }
}

// Copies value into the object at to, which shares no byte with it.
template <class T>
[[gnu::always_inline]] inline void copy_fresh_value_(T* to, T const& value) noexcept {
    if constexpr (has_fresh_parts_<T>()) {
        void* const target = to;
        copy_fresh_bytes_(static_cast<unsigned char*>(target), value);
    } else {
        *to = value;
    }
}

}  // namespace foundation::core::detail
