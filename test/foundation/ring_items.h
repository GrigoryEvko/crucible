#pragma once

// The kinds of items that a ring carries, in one place for each test of a ring and of its
// cells.
//
//   for_each_ring_item(body)   calls body.template operator()<Kind>() for each kind
//
// A kind has the type Item, and make(number) gives an item that differs for each number.
// The doors of a ring copy an item in more than one way: by its parts, in words, in a run,
// and in place.  Each way must take each kind.  A copy through a pointer to bytes refuses a
// value with the tag of a sum, at compile time, so a test with numbers alone does not show
// that a door lost such an item.
//
// The list holds no Box.  A Box moves through a channel form of its own
// (fixy/concurrent/PermissionedBoxChannel.h), and the tests of that form hold it.

#include <fixy/Core.h>
#include <foundation/core/Array.h>
#include <foundation/core/Equatable.h>

#include <cstddef>
#include <cstdint>

namespace foundation_test {

// A plain number.
struct NumberItem final {
    using Item = std::uint64_t;
    [[nodiscard]] static Item make(std::uint64_t number) noexcept { return number + 1; }
};

// A number of one byte.
struct ByteItem final {
    using Item = std::uint8_t;
    [[nodiscard]] static Item make(std::uint64_t number) noexcept {
        return ::fixy::wrapping_narrow<std::uint8_t>(number + 1);
    }
};

// A class with small members of three widths.
struct SmallMembers final {
    std::uint32_t word = 0;
    std::uint16_t half = 0;
    std::uint8_t low = 0;
    std::uint8_t high = 0;
    [[nodiscard]] bool operator==(SmallMembers const&) const noexcept = default;
};
struct SmallMembersItem final {
    using Item = SmallMembers;
    [[nodiscard]] static Item make(std::uint64_t number) noexcept {
        return {.word = ::fixy::wrapping_narrow<std::uint32_t>(number + 1),
                .half = ::fixy::wrapping_narrow<std::uint16_t>(number + 2),
                .low = ::fixy::wrapping_narrow<std::uint8_t>(number + 3),
                .high = ::fixy::wrapping_narrow<std::uint8_t>(number + 4)};
    }
};

// A class whose padding has a name.
struct NamedPadding final {
    std::uint64_t word = 0;
    std::uint32_t half = 0;
    [[= ::foundation::core::pad_part{}]] ::fixy::FixedArray<std::uint8_t, 4> pad{};
    [[nodiscard]] bool operator==(NamedPadding const&) const noexcept = default;
};
struct NamedPaddingItem final {
    using Item = NamedPadding;
    [[nodiscard]] static Item make(std::uint64_t number) noexcept {
        return {.word = number + 1, .half = ::fixy::wrapping_narrow<std::uint32_t>(number + 2)};
    }
};

// A class of more bytes than two lines of the cache.
struct WideItem final {
    using Item = ::fixy::FixedArray<std::uint64_t, 20>;
    [[nodiscard]] static Item make(std::uint64_t number) noexcept {
        Item item{};
        for (auto const at : item.indices())
            item.set(at, number + at.raw() + 1);
        return item;
    }
};

// An Option, with a value and without one in turn.
struct OptionItem final {
    using Item = ::fixy::Option<std::uint64_t>;
    [[nodiscard]] static Item make(std::uint64_t number) noexcept {
        if (number % 4 == 3) return ::fixy::none;
        return ::fixy::some(number + 1);
    }
};

// A class that holds an Option beside a number.
struct HoldsOption final {
    std::uint64_t word = 0;
    ::fixy::Option<std::uint64_t> choice{};
    [[nodiscard]] bool operator==(HoldsOption const&) const noexcept = default;
};
struct HoldsOptionItem final {
    using Item = HoldsOption;
    [[nodiscard]] static Item make(std::uint64_t number) noexcept {
        return {.word = number + 1, .choice = OptionItem::make(number)};
    }
};

// A class that holds a OneOf, with each of its two types in turn.  A OneOf has no default
// value, and a cell of a ring starts with one, so no ring takes a OneOf by itself.
struct HoldsOneOf final {
    ::fixy::OneOf<std::uint64_t, std::uint32_t> choice{std::uint64_t{0}};
    [[nodiscard]] bool operator==(HoldsOneOf const&) const noexcept = default;
};
struct HoldsOneOfItem final {
    using Item = HoldsOneOf;
    [[nodiscard]] static Item make(std::uint64_t number) noexcept {
        if (number % 2 == 0) return {.choice{number + 1}};
        return {.choice{::fixy::wrapping_narrow<std::uint32_t>(number + 1)}};
    }
};

// A class that holds a Result, with a value and with an error in turn.  A Result has no
// default value, as a OneOf.
enum class ItemError : std::uint8_t {
    first = 0,
    second = 1,
};
struct HoldsResult final {
    ::fixy::Result<std::uint64_t, ItemError> answer{std::uint64_t{0}};
    [[nodiscard]] bool operator==(HoldsResult const&) const noexcept = default;
};
struct HoldsResultItem final {
    using Item = HoldsResult;
    [[nodiscard]] static Item make(std::uint64_t number) noexcept {
        if (number % 3 == 2) return {.answer = ::fixy::err(number % 2 == 0 ? ItemError::first : ItemError::second)};
        return {.answer{number + 1}};
    }
};

template <class Body>
void for_each_ring_item(Body const& body) {
    body.template operator()<NumberItem>();
    body.template operator()<ByteItem>();
    body.template operator()<SmallMembersItem>();
    body.template operator()<NamedPaddingItem>();
    body.template operator()<WideItem>();
    body.template operator()<OptionItem>();
    body.template operator()<HoldsOptionItem>();
    body.template operator()<HoldsOneOfItem>();
    body.template operator()<HoldsResultItem>();
}

// Count items of a kind, from number first on.  Complexity: linear in Count.
template <class Kind, std::size_t Count>
[[nodiscard]] ::fixy::FixedArray<typename Kind::Item, Count> make_items(std::uint64_t first) {
    ::fixy::FixedArray<typename Kind::Item, Count> items{};
    for (auto const at : items.indices())
        items.set(at, Kind::make(first + at.raw()));
    return items;
}

// True when items are the first items of a kind from number first on.  Complexity: linear in
// the items.
template <class Kind>
[[nodiscard]] bool are_made_from(::fixy::View<typename Kind::Item const> items, std::uint64_t first) {
    std::uint64_t number = first;
    for (typename Kind::Item const& item : items) {
        if (!(item == Kind::make(number))) return false;
        ++number;
    }
    return true;
}

}  // namespace foundation_test
