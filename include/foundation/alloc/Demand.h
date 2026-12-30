#pragma once

// The most memory that a value of a type holds, from its type alone.
//
//   memory_answer_v<T>         the bound of the blocks that a T holds, or the class that
//                              has none
//   HasMemoryBound<T>          true when each block of a T has a bound
//   most_memory_of<T>()        the bound, for a type that has one
//   count_slots_of<T, Hand>()  the slots for a T in the members of the class Hand
//   bound_part<Part, Hands...>()
//                              the bound of a part whose sides have the classes Hands in
//                              hand
//
// Blocks
//   A value holds the blocks of its owners, at each depth.  The storage facts of an owner
//   (foundation/core/Storage.h) name the layout of a block, or the bytes of a count of
//   rows.  The fold walks the bases and the members of a class (TypeParts of
//   foundation/core/TypeParts.h) and adds the blocks up.  A sum, such as an Option or a
//   OneOf, holds one alternative, so it adds the largest one.  A borrow holds no block.
//   The bytes of the value itself stand in its owner, so they are no part of the bound.
//
// Rows
//   A block with a count of the run time has a bound only when its class states the most
//   rows:
//
//       static constexpr core::ElementCount most_rows{4096};
//
//   The count holds for each such block of the class and of its members, up to a member
//   whose class states its own.  The code that builds the class proves the count.
//
// Statement
//   A class whose blocks the walk cannot read states them itself, in one of two forms:
//
//       static consteval MemoryBound most_memory() noexcept;
//       static consteval core::ByteCount most_heap_bytes(core::ElementCount rows) noexcept;
//
//   The second form gets the most rows of the class that holds it.
//
// No bound
//   A block with no most rows has no bound.  An owner that releases its resource itself, or a
//   class whose destructor does work that no part of it explains, has none until it states one.  The type then does not satisfy HasMemoryBound, and a call of
//   most_memory_of stops the build with the name of the class.  No large number stands in for a bound.
//
// Part
//   A part that states its facts (StatesPlaces of foundation/alloc/PlaceFacts.h) holds its
//   own blocks, and the blocks of its most contents, in its places and in the empty places
//   that it keeps.  bound_part adds the contents that a side has in hand.  A side keeps those in
//   one class of its own, so the compiler counts its slots, and a slot that a later change
//   adds raises the bound.
//
// Heap and pages
//   HeldMemory of foundation/alloc/HeldMemory.h counts each block of the heap up to its
//   largest class.  Own pages, such as those of a PageBox, do not stand in it.  So a sum
//   with the count of HeldMemory adds only the own pages (one count of misc/FORESIGHT.md).
//
// Compile time
//   Only a file that asks for a bound includes this header.  The walk keeps one answer for
//   each type and count of rows.

#include <foundation/alloc/Layout.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Protocol.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Storage.h>
#include <foundation/core/TypeParts.h>

#include <concepts>
#include <cstddef>
#include <meta>
#include <type_traits>

namespace foundation::alloc {

namespace detail {

// A class that states the bound of its blocks, and one that states it for a count of rows.
template <class T>
concept StatesMemory = requires {
    { T::most_memory() } noexcept -> std::same_as<MemoryBound>;
};
template <class T>
concept StatesHeapBytesOfRows = requires {
    { T::most_heap_bytes(core::ElementCount{std::size_t{1}}) } noexcept -> std::same_as<core::ByteCount>;
};
template <class T>
concept StatesMostRows = requires {
    { T::most_rows } -> std::convertible_to<core::ElementCount>;
};

// No class above states the most rows.
inline constexpr std::size_t kNoRows = 0;

// The answer of the walk for one type: the bound, or the class with no bound.
struct MemoryAnswer final {
    MemoryBound bound{};
    std::meta::info unbounded{};

    [[nodiscard]] consteval bool has_bound() const { return unbounded == std::meta::info{}; }
    // The answer of two parts that live at one time.  The first class with no bound stays.
    [[nodiscard]] consteval MemoryAnswer with(MemoryAnswer const& other) const {
        if (!has_bound()) return *this;
        if (!other.has_bound()) return other;
        return MemoryAnswer{.bound = bound + other.bound};
    }
    [[nodiscard]] consteval MemoryAnswer or_(MemoryAnswer const& other) const {
        if (!has_bound()) return *this;
        if (!other.has_bound()) return other;
        return MemoryAnswer{.bound = bound.or_the_larger(other.bound)};
    }
    [[nodiscard]] consteval MemoryAnswer times(std::size_t count) const {
        return has_bound() ? MemoryAnswer{.bound = bound.times(core::ElementCount{count})} : *this;
    }
};

// What the classes around a type state for it: the most rows of a block, or kNoRows, and the
// content of the part that holds the type, or a null reflection.
struct Around final {
    std::size_t rows = kNoRows;
    std::meta::info content{};
};

template <class T, std::size_t Rows, std::meta::info Content>
[[nodiscard]] consteval MemoryAnswer read_memory_();

// The kept answer of one type, with what the classes around it state.
template <class T, std::size_t Rows, std::meta::info Content>
inline constexpr MemoryAnswer kept_memory_v = read_memory_<T, Rows, Content>();

[[nodiscard]] consteval MemoryAnswer kept_memory_of_(std::meta::info type, Around around) {
    std::meta::info const bare = std::meta::remove_cv(std::meta::dealias(type));
    if (!std::meta::is_class_type(bare) && !std::meta::is_union_type(bare)) return MemoryAnswer{};
    return std::meta::extract<MemoryAnswer const&>(
        std::meta::substitute(^^kept_memory_v, {bare, std::meta::reflect_constant(around.rows),
                                                std::meta::reflect_constant(around.content)}));
}

// The answer of an element and of an array of them.
[[nodiscard]] consteval MemoryAnswer memory_of_held_(std::meta::info type, Around around) {
    std::meta::info const bare = std::meta::remove_cv(std::meta::dealias(type));
    if (!std::meta::is_array_type(bare)) return kept_memory_of_(bare, around);
    return memory_of_held_(std::meta::remove_extent(bare), around).times(std::meta::extent(bare));
}

// The answer of the block of an owner: the bytes of its layout, and the blocks of its
// elements.  A block of a place with a state, such as an arena, stands in the bytes of
// that place.
template <class Facts, std::size_t Rows>
[[nodiscard]] consteval MemoryAnswer memory_of_block_(std::meta::info owner) {
    std::size_t bytes = 0;
    std::size_t elements = 0;
    if constexpr (core::detail::ConstantStorage<Facts>) {
        bytes = Facts::layout.bytes().raw();
        if constexpr (!std::is_void_v<typename Facts::element>) elements = bytes / sizeof(typename Facts::element);
    } else {
        if constexpr (Rows == kNoRows) return MemoryAnswer{.unbounded = owner};
        bytes = Facts::bytes_of(core::ElementCount{Rows}).raw();
        elements = Rows;
    }
    MemoryAnswer answer{};
    if constexpr (core::AllocationCapability<typename Facts::place>) {
        answer.bound.heap = block_bytes(core::ByteCount{bytes});
    }
    if constexpr (std::is_void_v<typename Facts::element>) {
        return answer;
    } else {
        return answer.with(memory_of_held_(^^typename Facts::element, Around{.rows = Rows}).times(elements));
    }
}

// True for a class whose own destructor does work that no part of it explains: no base and no
// member has a destructor with work, and none is the state of an owner that names its facts.
// Such a class can give a block back that the walk does not see.
template <class T>
[[nodiscard]] consteval bool hides_its_release_() {
    if constexpr (std::is_trivially_destructible_v<T>) {
        return false;
    } else {
        constexpr core::detail::TypeParts const& parts = core::detail::held_parts_v<T>;
        core::detail::PartRun const run = parts.run();
        for (std::size_t index = 0; index < parts.size; ++index) {
            if (run[index].has(core::detail::PartFact::was_reference)) continue;
            std::meta::info const part = std::meta::remove_all_extents(run[index].type);
            if (!std::meta::is_trivially_destructible_type(part)) return false;
            if (std::meta::is_class_type(part)
                && std::meta::extract<bool>(std::meta::substitute(^^core::NamesItsFacts, {part}))) {
                return false;
            }
        }
        return true;
    }
}

// The blocks of the contents of a part that states its places: the places, and the empty
// places that it keeps.  A part that wraps another one of the same content, such as a parked
// channel, holds each content one time, and the outer part counts it.
template <class T, std::meta::info Content>
[[nodiscard]] consteval MemoryAnswer memory_of_contents_() {
    constexpr std::meta::info own = std::meta::remove_cv(std::meta::dealias(^^typename T::value_type));
    if constexpr (own == Content) {
        return MemoryAnswer{};
    } else {
        PlaceFacts const facts = T::place_facts();
        return memory_of_held_(own, Around{}).times(core::strict_add(facts.places.raw(), facts.kept_empty.raw()));
    }
}

// The walk of one class (blocks).  Complexity: linear in the bases and the members of the
// class, and one read of the kept answer of each.
template <class T, std::size_t Outer, std::meta::info Content>
[[nodiscard]] consteval MemoryAnswer read_memory_() {
    if constexpr (StatesMemory<T>) {
        return MemoryAnswer{.bound = T::most_memory()};
    } else {
        constexpr std::size_t rows = [] consteval {
            if constexpr (StatesMostRows<T>) return core::ElementCount{T::most_rows}.raw();
            return Outer;
        }();
        if constexpr (StatesHeapBytesOfRows<T>) {
            if constexpr (rows == kNoRows) return MemoryAnswer{.unbounded = ^^T};
            return MemoryAnswer{.bound = {.heap = T::most_heap_bytes(core::ElementCount{rows})}};
        } else if constexpr (core::detail::is_sum_at(^^T)) {
            MemoryAnswer answer{};
            for (std::size_t index = 0; index < core::detail::sum_alternative_count_at(^^T); ++index) {
                answer =
                    answer.or_(memory_of_held_(core::detail::sum_alternative_at(^^T, index), Around{.rows = rows}));
            }
            return answer;
        } else if constexpr (core::NamesItsFacts<T>) {
            return memory_of_block_<typename T::facts, rows>(^^T);
        } else if constexpr (requires { requires core::HoldsNoHeapStorage<T>; }) {
            return MemoryAnswer{.unbounded = ^^T};
        } else {
            constexpr core::detail::TypeParts const& parts = core::detail::held_parts_v<T>;
            if (parts.is_plain || parts.is_borrow) return MemoryAnswer{};
            MemoryAnswer answer{};
            Around around{.rows = rows, .content = Content};
            if constexpr (StatesPlaces<T>) {
                answer = memory_of_contents_<T, Content>();
                around.content = std::meta::remove_cv(std::meta::dealias(^^typename T::value_type));
            } else if (hides_its_release_<T>()) {
                return MemoryAnswer{.unbounded = ^^T};
            }
            core::detail::PartRun const run = parts.run();
            for (std::size_t index = 0; index < parts.size; ++index) {
                core::detail::TypePart const part = run[index];
                if (part.has(core::detail::PartFact::was_reference) || part.has(core::detail::PartFact::is_plain))
                    continue;
                answer = answer.with(memory_of_held_(part.type, around));
            }
            return answer;
        }
    }
}

// The slots for a content in one held type (count_slots_of).
[[nodiscard]] consteval std::size_t count_slots_in_(std::meta::info content, std::meta::info type) {
    std::meta::info const bare = std::meta::remove_cv(std::meta::dealias(type));
    if (bare == content) return 1;
    if (std::meta::is_array_type(bare)) {
        return core::strict_mul(count_slots_in_(content, std::meta::remove_extent(bare)), std::meta::extent(bare));
    }
    if (!std::meta::is_class_type(bare)) return 0;
    std::size_t count = 0;
    if (core::detail::is_sum_at(bare)) {
        for (std::size_t index = 0; index < core::detail::sum_alternative_count_at(bare); ++index) {
            count = core::max(count, count_slots_in_(content, core::detail::sum_alternative_at(bare, index)));
        }
        return count;
    }
    core::detail::TypeParts const& parts =
        std::meta::extract<core::detail::TypeParts const&>(core::detail::kept_held_parts_of(bare));
    core::detail::PartRun const run = parts.run();
    for (std::size_t index = 0; index < parts.size; ++index) {
        if (run[index].has(core::detail::PartFact::was_reference)) continue;
        count = core::strict_add(count, count_slots_in_(content, run[index].type));
    }
    return count;
}

}  // namespace detail

template <class T>
inline constexpr detail::MemoryAnswer memory_answer_v = detail::memory_of_held_(^^T, detail::Around{});

// A type whose blocks each have a bound (no bound).
template <class T>
concept HasMemoryBound = memory_answer_v<T>.has_bound();

// The most memory of the blocks of a T, at each depth.  The bytes of the T itself stand in
// its owner.  A T with no bound stops the build, and the second message names the class.
template <class T>
[[nodiscard]] consteval MemoryBound most_memory_of() noexcept {
    static_assert(HasMemoryBound<T>,
                  "most_memory_of: a block of this type has no bound.  State most_rows in the class that holds the "
                  "block, or state most_memory() or most_heap_bytes(rows) in the class that owns it.  The next message "
                  "names the class");
    if constexpr (!HasMemoryBound<T>) {
        static_assert(HasMemoryBound<T>, std::meta::display_string_of(memory_answer_v<T>.unbounded));
    }
    return memory_answer_v<T>.bound;
}

// The slots for a T among the members of Hand: what the holder of a Hand has in hand at
// one time.  A sum has the slots of its largest alternative.
template <class T, class Hand>
[[nodiscard]] consteval core::ElementCount count_slots_of() noexcept {
    return core::ElementCount{detail::count_slots_in_(std::meta::remove_cv(std::meta::dealias(^^T)), ^^Hand)};
}

// The bound of a part whose sides have the classes Hands in hand (part).
template <StatesPlaces Part, class... Hands>
[[nodiscard]] consteval PartBound bound_part() noexcept {
    using Content = typename Part::value_type;
    std::size_t in_hand = 0;
    ((in_hand = core::strict_add(in_hand, count_slots_of<Content, Hands>().raw())), ...);
    PlaceFacts const facts = Part::place_facts();
    std::size_t const inside = core::strict_add(facts.places.raw(), facts.kept_empty.raw());
    return PartBound{.contents = core::ElementCount{core::strict_add(inside, in_hand)},
                     .memory = most_memory_of<Part>() + most_memory_of<Content>().times(core::ElementCount{in_hand})};
}

}  // namespace foundation::alloc
