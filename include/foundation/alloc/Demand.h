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
//   A count bounds a block only when the block has one slot for each row, which the state of
//   the owner says (has_slot_for_each_row).  An owner that grows holds an old and a new
//   block at one time, with more slots than rows, so it has no bound from a count.
//
// Statement
//   A class whose blocks the walk cannot read states them itself, in one of two forms:
//
//       static consteval MemoryBound most_memory() noexcept;
//       static consteval core::ByteCount most_heap_bytes(core::ElementCount rows) noexcept;
//
//   The second form gets the most rows of the class that holds it.  A class whose destructor has
//   a body that ends only its parts, such as a list that ends its elements or a channel that
//   ends its contents, carries the mark of foundation/core/Owner.h, and the walk reads them:
//
//       class [[= ::foundation::core::ends_only_its_parts{}]] Holder;
//
// No bound
//   A block with no most rows has no bound.  An owner that releases its resource itself has
//   none until it states one.  A class whose destructor has a body, or shows no destructor, has
//   none either, because the body can give back a block that the walk does not see.  The type
//   then does not satisfy HasMemoryBound, and a call of most_memory_of stops the build with the
//   name of the class.  No large number stands in for a bound.
//
// Part
//   A part that states its facts (StatesPlaces of foundation/alloc/PlaceFacts.h) holds its
//   own blocks, and the blocks of its most contents, in its places and in the empty places
//   that it keeps.  bound_part adds the contents that a side has in hand.  A side keeps those in
//   one class of its own, so the compiler counts its slots, and a slot that a later change
//   adds raises the bound.  A hand that holds a run of contents with a count of the run time
//   has no count of slots, and stops the build.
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
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Members.h>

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

// A state whose storage facts and count of rows give the bytes of all its blocks: one block of
// a constant layout, or one block with a slot for each row.
template <class State>
concept OneConstantBlock = core::detail::ConstantStorage<typename State::facts> && core::detail::ShowsOneBlock<State>;
template <class State>
concept OneBlockOfRows = core::detail::ShowsOneBlock<State> && requires { requires State::has_slot_for_each_row; };

// The answer of the block of the state of an owner: the bytes of its layout, and the blocks of
// its elements.  A block of a place with a state, such as an arena, stands in the bytes of
// that place.
template <class State, std::size_t Rows>
[[nodiscard]] consteval MemoryAnswer memory_of_block_() {
    using Facts = typename State::facts;
    std::size_t bytes = 0;
    std::size_t elements = 0;
    if constexpr (OneConstantBlock<State>) {
        bytes = Facts::layout.bytes().raw();
        if constexpr (!std::is_void_v<typename Facts::element>) elements = bytes / sizeof(typename Facts::element);
    } else if constexpr (OneBlockOfRows<State> && Rows != kNoRows) {
        bytes = Facts::bytes_of(core::ElementCount{Rows}).raw();
        elements = Rows;
    } else {
        return MemoryAnswer{.unbounded = ^^State};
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

// True for a class whose own destructor can give a block back that the walk does not see.  A
// destructor with no body of its own only ends the bases and the members, and the walk reads
// each of them.  A body explains itself when the class holds the state of an owner that names its
// facts, or carries the mark ends_only_its_parts.  A closure and a class with a private destructor show no
// destructor.
template <class T>
[[nodiscard]] consteval bool hides_its_release_() {
    if constexpr (std::is_trivially_destructible_v<T>
                  || ::foundation::reflect::carries_annotation(^^T, ^^core::ends_only_its_parts)) {
        return false;
    } else {
        std::meta::info const destructor =
            ::foundation::reflect::find_member(^^T, std::meta::access_context::unprivileged(),
                                               [](std::meta::info member) { return std::meta::is_destructor(member); });
        if (destructor != std::meta::info{} && !std::meta::is_user_provided(destructor)) return false;
        constexpr core::detail::TypeParts const& parts = core::detail::held_parts_v<T>;
        core::detail::PartRun const run = parts.run();
        for (std::size_t index = 0; index < parts.size; ++index) {
            if (run[index].has(core::detail::PartFact::was_reference)) continue;
            std::meta::info const part = run[index].type;
            if (std::meta::is_class_type(part)
                && std::meta::extract<bool>(std::meta::substitute(^^core::NamesItsFacts, {part}))) {
                return false;
            }
        }
        return true;
    }
}

// The blocks of the bases and of the members of a class.
template <class T>
[[nodiscard]] consteval MemoryAnswer memory_of_parts_(Around around) {
    core::detail::TypeParts const& parts = core::detail::held_parts_v<T>;
    core::detail::PartRun const run = parts.run();
    MemoryAnswer answer{};
    for (std::size_t index = 0; index < parts.size; ++index) {
        core::detail::TypePart const part = run[index];
        if (part.has(core::detail::PartFact::was_reference)) continue;
        answer = answer.with(memory_of_held_(part.type, around));
    }
    return answer;
}

// The contents that a part has room for: its places, and the empty places that it keeps.
template <StatesPlaces Part>
[[nodiscard]] consteval std::size_t room_of_() {
    PlaceFacts const facts = Part::place_facts();
    return core::strict_add(facts.places.raw(), facts.kept_empty.raw());
}

// The blocks of a part that states its places, with those of its contents.  A part that wraps
// another one of the same content, such as a parked channel, holds each content one time.  The
// outer part counts it, or the inner one when it has more places.
template <StatesPlaces T, std::size_t Rows, std::meta::info Content>
[[nodiscard]] consteval MemoryAnswer memory_of_part_() {
    constexpr std::meta::info own = std::meta::remove_cv(std::meta::dealias(^^typename T::value_type));
    MemoryAnswer const inside = memory_of_parts_<T>(Around{.rows = Rows, .content = Content});
    if constexpr (own == Content) {
        return inside;
    } else {
        MemoryAnswer const contents = memory_of_held_(own, Around{}).times(room_of_<T>());
        return contents.with(memory_of_parts_<T>(Around{.rows = Rows, .content = own})).or_(inside);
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
            return memory_of_block_<T, rows>();
        } else if constexpr (requires { requires core::HoldsNoHeapStorage<T>; }) {
            return MemoryAnswer{.unbounded = ^^T};
        } else if constexpr (core::detail::held_parts_v<T>.is_borrow) {
            return MemoryAnswer{};
        } else if constexpr (hides_its_release_<T>()) {
            return MemoryAnswer{.unbounded = ^^T};
        } else if constexpr (StatesPlaces<T>) {
            return memory_of_part_<T, rows, Content>();
        } else {
            return memory_of_parts_<T>(Around{.rows = rows, .content = Content});
        }
    }
}

// The slots for a content in one held type (count_slots_of), or the class whose slots have no
// count.
struct SlotAnswer final {
    std::size_t count = 0;
    std::meta::info unbounded{};

    [[nodiscard]] consteval bool has_count() const { return unbounded == std::meta::info{}; }
    [[nodiscard]] consteval SlotAnswer with(SlotAnswer const& other) const {
        if (!has_count()) return *this;
        if (!other.has_count()) return other;
        return SlotAnswer{.count = core::strict_add(count, other.count)};
    }
    [[nodiscard]] consteval SlotAnswer or_(SlotAnswer const& other) const {
        if (!has_count()) return *this;
        if (!other.has_count()) return other;
        return SlotAnswer{.count = core::max(count, other.count)};
    }
    [[nodiscard]] consteval SlotAnswer times(std::size_t factor) const {
        return has_count() ? SlotAnswer{.count = core::strict_mul(count, factor)} : *this;
    }
};

template <class T, std::meta::info Content>
[[nodiscard]] consteval SlotAnswer read_slots_();

template <class T, std::meta::info Content>
inline constexpr SlotAnswer kept_slots_v = read_slots_<T, Content>();

[[nodiscard]] consteval SlotAnswer slots_in_(std::meta::info content, std::meta::info type) {
    std::meta::info const bare = std::meta::remove_cv(std::meta::dealias(type));
    if (bare == content) return SlotAnswer{.count = 1};
    if (std::meta::is_array_type(bare)) {
        return slots_in_(content, std::meta::remove_extent(bare)).times(std::meta::extent(bare));
    }
    if (!std::meta::is_class_type(bare) && !std::meta::is_union_type(bare)) return SlotAnswer{};
    return std::meta::extract<SlotAnswer const&>(
        std::meta::substitute(^^kept_slots_v, {bare, std::meta::reflect_constant(content)}));
}

// The slots in the elements of the block of an owner.  A count of the run time has no bound
// here, because a hand states no most rows.
template <class State, std::meta::info Content>
[[nodiscard]] consteval SlotAnswer slots_in_block_() {
    using Facts = typename State::facts;
    if constexpr (std::is_void_v<typename Facts::element>) {
        return SlotAnswer{};
    } else {
        SlotAnswer const one = slots_in_(Content, ^^typename Facts::element);
        if (one.has_count() && one.count == 0) return one;
        if constexpr (OneConstantBlock<State>) {
            return one.times(Facts::layout.bytes().raw() / sizeof(typename Facts::element));
        } else {
            return SlotAnswer{.unbounded = ^^State};
        }
    }
}

// The walk of one class (count_slots_of).  Complexity: as for read_memory_.
template <class T, std::meta::info Content>
[[nodiscard]] consteval SlotAnswer read_slots_() {
    SlotAnswer answer{};
    if constexpr (core::detail::is_sum_at(^^T)) {
        for (std::size_t index = 0; index < core::detail::sum_alternative_count_at(^^T); ++index) {
            answer = answer.or_(slots_in_(Content, core::detail::sum_alternative_at(^^T, index)));
        }
    } else if constexpr (core::NamesItsFacts<T>) {
        answer = slots_in_block_<T, Content>();
    } else if constexpr (!core::detail::held_parts_v<T>.is_borrow) {
        core::detail::TypeParts const& parts = core::detail::held_parts_v<T>;
        core::detail::PartRun const run = parts.run();
        for (std::size_t index = 0; index < parts.size; ++index) {
            if (run[index].has(core::detail::PartFact::was_reference)) continue;
            answer = answer.with(slots_in_(Content, run[index].type));
        }
        if constexpr (StatesPlaces<T>) {
            answer = answer.or_(slots_in_(Content, ^^typename T::value_type).times(room_of_<T>()));
        }
    }
    return answer;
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
// one time.  A sum has the slots of its largest alternative.  A Hand with a run of contents
// whose count comes at run time stops the build, and the second message names the class.
template <class T, class Hand>
[[nodiscard]] consteval core::ElementCount count_slots_of() noexcept {
    constexpr detail::SlotAnswer answer = detail::slots_in_(std::meta::remove_cv(std::meta::dealias(^^T)), ^^Hand);
    static_assert(answer.has_count(),
                  "count_slots_of: the hand holds a run of contents whose count comes at run time.  Hold them in a "
                  "FixedList, or in a part that states its places.  The next message names the class");
    if constexpr (!answer.has_count()) {
        static_assert(answer.has_count(), std::meta::display_string_of(answer.unbounded));
    }
    return core::ElementCount{answer.count};
}

// The bound of a part whose sides have the classes Hands in hand (part).  A borrow of a part
// holds no content, so the caller names the part itself.
template <StatesPlaces Part, class... Hands>
[[nodiscard]] consteval PartBound bound_part() noexcept {
    static_assert(!core::detail::held_parts_v<Part>.is_borrow,
                  "bound_part: this type borrows a part, and holds none of its contents.  Name the part");
    using Content = typename Part::value_type;
    std::size_t in_hand = 0;
    ((in_hand = core::strict_add(in_hand, count_slots_of<Content, Hands>().raw())), ...);
    std::size_t const inside = detail::room_of_<Part>();
    return PartBound{.contents = core::ElementCount{core::strict_add(inside, in_hand)},
                     .memory = most_memory_of<Part>() + most_memory_of<Content>().times(core::ElementCount{in_hand})};
}

}  // namespace foundation::alloc
