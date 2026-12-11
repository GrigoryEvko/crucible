#pragma once

// The stable identity image of a function and of a list of types.  A key
// that crosses a process boundary hashes these bytes with a keyed hash, in
// place of the 64-bit ids of foundation/reflect/Hash.h.  A peer that chooses
// its input can find two names of one 64-bit id, but two lists of names
// never give one image.
//
//   stable_function_name_text<FnPtr>()        the printed name of a function
//   stable_function_type_name_text<FnPtr>()   the stable name of its type
//   stable_name_text<T>()                     the stable name of a type
//   stable_identity_image<FnPtr, Types...>()  the image of the three kinds
//   numbered_identity_image<FnPtr, Family, Types...>()
//                                              the image of their declared
//                                              numbers, for a key that
//                                              another build reads
//
// The image is a list of fields.  Each field is its count of bytes as four
// little-endian bytes, and then its bytes.  The fields are the printed name
// of the function, the stable name of its type, and the stable name of each
// type of the list, in order.  The count in front of each field makes the
// image a function of the list of names: two lists give one image only when
// they hold the same names in the same order.
//
// Each text is the text that the 64-bit id of the same name hashes
// (foundation/reflect/StableIdentity.h).  So the image holds the bound of
// foundation/reflect/Hash.h: one toolchain gives one image for one entity,
// and two toolchains can give two.
//
// Complexity: linear in the total length of the names, at compile time.  The
// texts and the image have static storage, and a run-time read is a read of
// their bytes.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/reflect/NumberedId.h>
#include <foundation/reflect/StableIdentity.h>

#include <cstddef>
#include <cstdint>

namespace foundation::core {

template <auto FnPtr>
[[nodiscard]] constexpr TextView stable_function_name_text() noexcept {
    constexpr ::foundation::reflect::detail::NameChars name =
        ::foundation::reflect::stable_function_name_chars<^^::foundation::reflect::function_key<FnPtr>>();
    return mint_static_text(name.first, name.size);
}

template <auto FnPtr>
[[nodiscard]] constexpr TextView stable_function_type_name_text() noexcept {
    constexpr ::foundation::reflect::detail::NameChars name =
        ::foundation::reflect::stable_function_type_name_chars<^^::foundation::reflect::function_key<FnPtr>>();
    return mint_static_text(name.first, name.size);
}

template <class T>
[[nodiscard]] constexpr TextView stable_name_text() noexcept {
    constexpr ::foundation::reflect::detail::NameChars name = ::foundation::reflect::stable_name_chars<^^T>();
    return mint_static_text(name.first, name.size);
}

namespace detail {

// The image of the function FnPtr and of the list Types.
template <auto FnPtr, class... Types>
struct StableIdentity final {
    static constexpr std::size_t field_count = 2 + sizeof...(Types);

    static constexpr FixedArray<TextView, field_count> fields{
        stable_function_name_text<FnPtr>(),
        stable_function_type_name_text<FnPtr>(),
        stable_name_text<Types>()...,
    };

    static constexpr std::size_t count = [] consteval {
        std::size_t total = 0;
        for (TextView const field : fields) {
            total += 4 + field.size();
        }
        return total;
    }();

    static constexpr FixedArray<std::byte, count> image = build_fixed_array<std::byte, count>([](auto run) noexcept {
        auto cursor = run.begin();
        for (TextView const field : fields) {
            // The compiler cannot hold a name of 4 GiB, so each count fits its
            // four bytes.
            for (std::size_t shift = 0; shift < 32; shift += 8) {
                *cursor = static_cast<std::byte>(static_cast<std::uint8_t>(field.size() >> shift));
                ++cursor;
            }
            for (char const letter : field) {
                *cursor = static_cast<std::byte>(static_cast<unsigned char>(letter));
                ++cursor;
            }
        }
    });
};

}  // namespace detail

// The bytes of the image of the function FnPtr and of the list Types.
template <auto FnPtr, class... Types>
[[nodiscard]] constexpr View<std::byte const, detail::StableIdentity<FnPtr, Types...>::count>
stable_identity_image() noexcept {
    return detail::StableIdentity<FnPtr, Types...>::image.view();
}

namespace detail {

// The numbered image of the function FnPtr and of the list Types, in the
// family Family: the numbered words of the function and then of each type
// (foundation/reflect/NumberedId.h), each word as eight little-endian bytes.
template <auto FnPtr, ::foundation::reflect::numbered_family const& Family, class... Types>
struct NumberedIdentity final {
    static consteval void put_each_word(auto& emit) {
        ::foundation::reflect::put_numbered_function_words(std::meta::reflect_function(*FnPtr), Family, emit);
        (::foundation::reflect::put_numbered_words(^^Types, Family, emit), ...);
    }

    static constexpr std::size_t word_count = [] consteval {
        std::size_t total = 0;
        auto count = [&total](std::uint64_t) consteval { ++total; };
        put_each_word(count);
        return total;
    }();

    static constexpr FixedArray<std::uint64_t, word_count> words = [] consteval {
        FixedArray<std::uint64_t, word_count> out{};
        std::size_t place = 0;
        auto put = [&out, &place](std::uint64_t word) consteval {
            out.set(Index<word_count>::check(place).expect("the count pass counted each word"), word);
            ++place;
        };
        put_each_word(put);
        return out;
    }();

    static constexpr FixedArray<std::byte, 8 * word_count> image =
        build_fixed_array<std::byte, 8 * word_count>([](auto run) noexcept {
            auto cursor = run.begin();
            for (std::uint64_t const word : words) {
                for (std::size_t shift = 0; shift < 64; shift += 8) {
                    *cursor = static_cast<std::byte>(static_cast<std::uint8_t>(word >> shift));
                    ++cursor;
                }
            }
        });
};

}  // namespace detail

// The bytes of the numbered image of the function FnPtr and of the list
// Types, in the family Family.  The image reads the declared numbers and no
// name, so a rename, a move to another namespace and another toolchain keep
// it, and two lists of numbered trees give one image only when they are equal.
// A function or a type with no number stops the build, and the refusal names
// it and the family.  Complexity: linear in the nodes of the trees, at
// compile time, and the image has static storage.
template <auto FnPtr, ::foundation::reflect::numbered_family const& Family, class... Types>
[[nodiscard]] constexpr View<std::byte const, 8 * detail::NumberedIdentity<FnPtr, Family, Types...>::word_count>
numbered_identity_image() noexcept {
    return detail::NumberedIdentity<FnPtr, Family, Types...>::image.view();
}

}  // namespace foundation::core
