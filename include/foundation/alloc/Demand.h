#pragma once

// The most memory that a value of a type holds, from its type alone.
//
//   memory_answer_v<T>         the bound of the blocks that a T holds, or the reason and the
//                              class for which the walk has none
//   HasMemoryBound<T>          true when each block of a T has a bound
//   most_memory_of<T>()        the bound, for a type that has one
//   count_slots_of<T, Hand>()  the slots for a T in the members of the class Hand
//   HoldsNo<T, Held>           true when no value of a T holds a Held at any depth
//   bound_part<Part, Hands...>()
//                              the bound of a part whose sides have the classes Hands in
//                              hand
//   EachOf<Hand, Count>        the hands of Count threads of one side, for bound_part
//   EmptyHand                  the hand of a side that never has a content in hand, for bound_part
//   SharedLimit<Limit>         the limit on the rows of all contents of a part, for bound_part
//
// Number or refusal
//   The walk gives a number only for what it counted.  Each class is one of a closed list of
//   kinds (HeldKind), and each class or member outside of the list ends in a refusal that names
//   the class and the reason (WalkGap).  So a kind of member that a later change adds has no
//   bound until the walk knows it, and it never counts as zero.
//
// Blocks
//   A value holds the blocks of its owners, at each depth.  The storage facts of an owner
//   (foundation/core/Storage.h) name the layout of a block, or the bytes of a count of
//   slots.  The walk reads the bases and the members of a class (TypeParts of
//   foundation/core/TypeParts.h) and adds the blocks up.  A sum, such as an Option or a
//   OneOf, holds one alternative, so it adds the largest one.  A borrow holds no block.
//   The word and the cell of a Box count as the Box.  A block counts for each place, also in
//   an open heap scope.
//
// Rows
//   A block with a count of the run time has a bound only when its class states the most
//   rows:
//
//       static constexpr core::ElementCount most_rows{4096};
//
//   The count holds for each such block of the class and of its members, up to a member
//   whose class states its own.  The code that builds the class proves the count.  The state
//   of the owner tells the slots of a count of rows: slots_for, or freed_slots_for for an owner
//   whose doors end single elements.  An owner that grows holds an old and a new block at one
//   time, so its state gives no slots, and it has no bound.
//
// Statement
//   A class whose blocks the walk cannot read states them itself, in one of two forms:
//
//       static consteval MemoryBound most_memory() noexcept;
//       static consteval core::ByteCount most_heap_bytes(core::ElementCount rows) noexcept;
//
//   The second form gets the most rows of the class that holds it.  A statement of the memory
//   takes the place of the walk, so it counts each member of the class.  A class whose
//   destructor has a body that ends only its parts, such as a list that ends its elements or a
//   channel that ends its contents, carries the mark of foundation/core/Owner.h, and the walk
//   reads them:
//
//       class [[= ::foundation::core::ends_only_its_parts{}]] Holder;
//
//   A statement counts only for the class that declares it, and no derived class inherits it.  A
//   statement in a wrong form, such as a private one or one of another type, has no bound.
//
// Part
//   A part that states its facts (StatesPlaces of foundation/alloc/PlaceFacts.h) holds its
//   own blocks, and the blocks of its most contents, in its places and in the empty places
//   that it keeps.  The places count each content that the part holds, also one in a member.
//   bound_part adds the contents that a side has in hand.  A side keeps those in one class of
//   its own, so the compiler counts its slots, and a slot that a later change adds raises the
//   bound.  An object, a Box of it, and the word and the cell of the Box are each one slot.  A
//   hand that holds a run of contents with a count of the run time stops the build.
//   bound_part does not add the other blocks of a hand.
//
//   A content that holds a block takes its memory along when a side has it in hand.  So for such a
//   part, bound_part asks for the hand of each side, and EmptyHand states that a side has none.  A
//   number with no word about the hands would be too small, and nobody would see it.  A part whose
//   places count the contents in hand needs no hand (HandCount of foundation/alloc/PlaceFacts.h).
//
// Shared limit
//   The contents of a part can hold rows of a count of the run time, and a limit beside the
//   part can bound the rows of all contents together.  Each content then names that limit, and
//   it states the bytes of some contents that share a count of rows:
//
//       using shares_limit_of = Limit;
//       static consteval core::ByteCount most_shared_heap_bytes(core::ElementCount rows,
//                                                               core::ElementCount contents) noexcept;
//
//   The limit states the most rows of all contents (most_rows).  The bytes of some contents do
//   not follow from those of one content, because a block can have slots for more rows than it
//   holds.  The statement counts each block that a content holds, as most_memory() does.
//
//   The caller of bound_part gives SharedLimit<Limit> beside the hands, with the type of the
//   object that counts the rows, as in SharedLimit<decltype(Owner::rows_)>.  That type is the
//   limit or derives from it.  Without it, the part has no bound: a limit that no part of the
//   pipeline holds bounds nothing.  The code of that object proves that each content in the
//   part and in a hand has its rows in the count.
//
// Limits
//   These are in no bound:
//     - The bytes of the value itself.  They stand in its owner.
//     - The memory that the allocator keeps (HeldMemory of foundation/alloc/HeldMemory.h).
//     - A static or a thread_local member.  It belongs to no value of the class.
//     - A block behind a reference or a borrow.  Its owner counts it.
//     - A block that an integer names, or an object in the bytes of an arena.  No type tells
//       of the two.
//
// Heap and pages
//   HeldMemory counts each block of the heap up to its largest class.  Own pages, such as
//   those of a PageBox, do not stand in it.  So a sum with the count of HeldMemory adds only
//   the own pages (one count of misc/FORESIGHT.md).
//
// Compile time
//   Only a file that asks for a bound includes this header.  The walk keeps one answer for
//   each type and what stands around it.

#include <foundation/alloc/Layout.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Protocol.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Storage.h>
#include <foundation/core/TypeParts.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/ConstevalList.h>
#include <foundation/reflect/Members.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace foundation::alloc {

// The hands of Count threads that each have a Hand (bound_part).
template <class Hand, std::size_t Count>
struct EachOf final {};

// The hand of a side that never has a content in hand, such as one that gives each content on inside of
// one call (bound_part).
struct EmptyHand final {};

// The limit that the contents of a part share (bound_part).
template <class Limit>
struct SharedLimit final {};

namespace detail {

// What a class states of its blocks.  Each concept asks for the exact form.
template <std::size_t Rows>
struct RowsConstant final {};
template <class T>
concept StatesMostRows = requires {
    requires std::same_as<std::remove_cvref_t<decltype(T::most_rows)>, core::ElementCount>;
    typename RowsConstant<T::most_rows.raw()>;
};
template <class T>
concept StatesMemory = requires {
    { T::most_memory() } noexcept -> std::same_as<MemoryBound>;
};
template <class T>
concept StatesHeapBytesOfRows = requires {
    { T::most_heap_bytes(core::ElementCount{std::size_t{1}}) } noexcept -> std::same_as<core::ByteCount>;
};
template <class T>
concept StatesSharedLimit = requires(core::ElementCount count) {
    requires StatesMostRows<typename T::shares_limit_of>;
    { T::most_shared_heap_bytes(count, count) } noexcept -> std::same_as<core::ByteCount>;
};

// Why the walk has no number for a type.
enum class WalkGap : std::uint8_t {
    none = 0,
    // A block with a count of the run time in a class that states no most rows.
    no_rows,
    // most_rows of zero.
    zero_rows,
    // A state that shows some blocks, or that tells no slots for a count of rows.
    no_slots,
    // A statement whose name the class declares and whose form is wrong.
    wrong_rows,
    wrong_memory,
    wrong_heap_bytes,
    wrong_places,
    // An owner that releases its resource itself.
    releases_itself,
    // A destructor with a body that nothing explains.
    hidden_release,
    // A class whose state reflection does not show.
    hidden_state,
    raw_pointer,
    // A class that holds itself, or that nests deeper than kMostNesting blocks.
    nests_too_deep,
    too_large,
    // A run of contents in a hand, with a count of the run time.
    run_in_hand,
};

// The answer of a walk: an amount, or the reason and the class for which there is none.
template <class Amount>
struct WalkAnswer final {
    Amount amount{};
    WalkGap gap = WalkGap::none;
    std::meta::info culprit{};

    [[nodiscard]] consteval bool has_number() const { return gap == WalkGap::none; }
};
// The slots for a content in a hand.
struct HandAmount final {
    std::size_t slots = 0;
};
using MemoryAnswer = WalkAnswer<MemoryBound>;
using SlotAnswer = WalkAnswer<HandAmount>;

// The largest amount of an answer.  No sum of two amounts wraps.
inline constexpr std::size_t kMostAmount = std::size_t{1} << 62;
// The most blocks around a class, one inside of the other.
inline constexpr std::size_t kMostNesting = 32;
// No class states the most rows.
inline constexpr std::size_t kNoRows = 0;

// The arithmetic of the two amounts, and the test that a result is an amount.
[[nodiscard]] consteval bool is_amount_(HandAmount amount) { return amount.slots <= kMostAmount; }
[[nodiscard]] consteval bool is_amount_(MemoryBound bound) {
    return bound.heap.raw() <= kMostAmount && bound.own_pages.raw() <= kMostAmount;
}
[[nodiscard]] consteval HandAmount sum_of_(HandAmount left, HandAmount right) {
    return HandAmount{left.slots + right.slots};
}
[[nodiscard]] consteval MemoryBound sum_of_(MemoryBound left, MemoryBound right) { return left + right; }
[[nodiscard]] consteval HandAmount larger_of_(HandAmount left, HandAmount right) {
    return HandAmount{core::max(left.slots, right.slots)};
}
[[nodiscard]] consteval MemoryBound larger_of_(MemoryBound left, MemoryBound right) {
    return left.or_the_larger(right);
}
[[nodiscard]] consteval bool fits_product_(std::size_t amount, std::size_t count) {
    return count == 0 || amount <= kMostAmount / count;
}
[[nodiscard]] consteval bool fits_product_(HandAmount amount, std::size_t count) {
    return fits_product_(amount.slots, count);
}
[[nodiscard]] consteval bool fits_product_(MemoryBound amount, std::size_t count) {
    return fits_product_(amount.heap.raw(), count) && fits_product_(amount.own_pages.raw(), count);
}
[[nodiscard]] consteval HandAmount product_of_(HandAmount amount, std::size_t count) {
    return HandAmount{amount.slots * count};
}
[[nodiscard]] consteval MemoryBound product_of_(MemoryBound amount, std::size_t count) {
    return amount.times(core::ElementCount{count});
}

// The answer of an amount that a class or a layout gives.
template <class Amount>
[[nodiscard]] consteval WalkAnswer<Amount> answer_of_(Amount amount, std::meta::info holder) {
    if (!is_amount_(amount)) return WalkAnswer<Amount>{.gap = WalkGap::too_large, .culprit = holder};
    return WalkAnswer<Amount>{.amount = amount};
}
// The answer of two things that live at one time, of one of two, and of count things.  The
// first gap stays, and holder is the class that a result past the largest amount names.
template <class Amount>
[[nodiscard]] consteval WalkAnswer<Amount> add_(WalkAnswer<Amount> const& left, WalkAnswer<Amount> const& right,
                                                std::meta::info holder) {
    if (!left.has_number()) return left;
    if (!right.has_number()) return right;
    return answer_of_(sum_of_(left.amount, right.amount), holder);
}
template <class Amount>
[[nodiscard]] consteval WalkAnswer<Amount> larger_(WalkAnswer<Amount> const& left, WalkAnswer<Amount> const& right) {
    if (!left.has_number()) return left;
    if (!right.has_number()) return right;
    return WalkAnswer<Amount>{.amount = larger_of_(left.amount, right.amount)};
}
template <class Amount>
[[nodiscard]] consteval WalkAnswer<Amount> times_(WalkAnswer<Amount> const& one, std::size_t count,
                                                  std::meta::info holder) {
    if (!one.has_number()) return one;
    if (!fits_product_(one.amount, count)) {
        return WalkAnswer<Amount>{.gap = WalkGap::too_large, .culprit = holder};
    }
    return WalkAnswer<Amount>{.amount = product_of_(one.amount, count)};
}

// What a class declares itself, also in private: the names of the statements, and a destructor
// with a body.  A name of a base is not in it, so no derived class inherits a statement.
struct OwnStatements final {
    bool has_rows = false;
    bool has_memory = false;
    bool has_heap_bytes = false;
    bool has_places = false;
    bool has_shared_limit = false;
    bool has_release_body = false;
};
// Complexity: linear in the members of the class.
[[nodiscard]] consteval OwnStatements read_own_statements_(std::meta::info type) {
    using ::foundation::reflect::has_identifier_named;
    OwnStatements found{};
    // The visitor gives false for each member, so it sees each one.
    static_cast<void>(::foundation::reflect::find_member(
        type, std::meta::access_context::unchecked(), [&found](std::meta::info member) {
            if (std::meta::is_destructor(member)) {
                found.has_release_body = found.has_release_body || std::meta::is_user_provided(member);
            } else {
                found.has_rows = found.has_rows || has_identifier_named(member, "most_rows");
                found.has_memory = found.has_memory || has_identifier_named(member, "most_memory");
                found.has_heap_bytes = found.has_heap_bytes || has_identifier_named(member, "most_heap_bytes");
                found.has_places = found.has_places || has_identifier_named(member, "place_facts");
                found.has_shared_limit = found.has_shared_limit || has_identifier_named(member, "shares_limit_of");
            }
            return false;
        }));
    return found;
}
template <class T>
inline constexpr OwnStatements own_statements_v = read_own_statements_(^^T);

// The gap of a statement whose name the class declares and whose form is wrong.
template <class T>
[[nodiscard]] consteval WalkGap wrong_statement_of_() {
    constexpr OwnStatements said = own_statements_v<T>;
    if constexpr (said.has_rows && !StatesMostRows<T>) {
        return WalkGap::wrong_rows;
    } else if constexpr (said.has_memory && !StatesMemory<T>) {
        return WalkGap::wrong_memory;
    } else if constexpr (said.has_heap_bytes && !StatesHeapBytesOfRows<T>) {
        return WalkGap::wrong_heap_bytes;
    } else if constexpr (said.has_places && !StatesPlaces<T>) {
        return WalkGap::wrong_places;
    } else {
        return WalkGap::none;
    }
}

// The kinds of a class that the two walks know: the closed list.  A class of no kind here is
// unknown, and its gap tells why.
enum class HeldKind : std::uint8_t {
    unknown = 0,
    // An Option, a Result or a OneOf: one of its alternatives.
    sum,
    // The state of an owner that names the facts of its storage.
    block,
    // A borrow, or a call through one: it holds nothing.
    borrow,
    // A class that holds its bases and its members, and nothing else.
    parts,
};
struct ClassKind final {
    HeldKind kind = HeldKind::unknown;
    WalkGap gap = WalkGap::none;
};

// True when the state of an owner among the bases and the members explains the body of the
// destructor: the body gives the block of that state back.
template <class T>
[[nodiscard]] consteval bool holds_a_state_() {
    core::detail::TypeParts const& parts = core::detail::held_parts_v<T>;
    core::detail::PartRun const run = parts.run();
    for (std::size_t index = 0; index < parts.size; ++index) {
        std::meta::info const part = run[index].type;
        if (!run[index].has(core::detail::PartFact::was_reference) && std::meta::is_class_type(part)
            && std::meta::extract<bool>(std::meta::substitute(^^core::NamesItsFacts, {part}))) {
            return true;
        }
    }
    return false;
}

// True for a pointer member of an owner of the base beside the state of that owner: a cursor
// into the block of the state, such as the current byte of an arena.
template <class T>
[[nodiscard]] consteval bool is_cursor_of_an_owner_(std::meta::info member) {
    return std::meta::is_pointer_type(member) && ::foundation::reflect::is_class_of_the_base_(^^T)
        && holds_a_state_<T>();
}

// A destructor with no body of its own only ends the bases and the members, and the walk reads
// each of them.  A closure has no body there, and a compiler that does not show its captures
// gives it a hidden state.
template <class T>
[[nodiscard]] consteval ClassKind read_kind_() {
    if constexpr (core::detail::is_sum_at(^^T)) {
        return ClassKind{.kind = HeldKind::sum};
    } else if constexpr (core::NamesItsFacts<T>) {
        return ClassKind{.kind = HeldKind::block};
    } else if constexpr (wrong_statement_of_<T>() != WalkGap::none) {
        return ClassKind{.gap = wrong_statement_of_<T>()};
    } else if constexpr (requires { requires core::HoldsNoHeapStorage<T>; }) {
        return ClassKind{.gap = WalkGap::releases_itself};
    } else {
        core::detail::TypeParts const& parts = core::detail::held_parts_v<T>;
        if (parts.is_unreadable) return ClassKind{.gap = WalkGap::hidden_state};
        if constexpr (std::is_trivially_destructible_v<T>) {
            bool const is_borrow =
                parts.is_borrow || parts.is_frame_borrow || parts.refers_static || parts.states_calls_erased;
            return ClassKind{.kind = is_borrow ? HeldKind::borrow : HeldKind::parts};
        } else {
            bool const is_explained = !own_statements_v<T>.has_release_body
                                   || ::foundation::reflect::carries_annotation(^^T, ^^core::ends_only_its_parts)
                                   || holds_a_state_<T>();
            if (!is_explained) return ClassKind{.gap = WalkGap::hidden_release};
            return ClassKind{.kind = HeldKind::parts};
        }
    }
}
template <class T>
inline constexpr ClassKind class_kind_v = read_kind_<T>();

// The type of a Box for its word and its cell, and each other type itself.
[[nodiscard]] consteval std::meta::info box_of_word_(std::meta::info bare) {
    if (!std::meta::is_class_type(bare) || !std::meta::has_template_arguments(bare)) return bare;
    std::meta::info const family = std::meta::template_of(bare);
    bool const is_word = family == ^^core::BoxWord || family == ^^core::BoxCell;
    if (!is_word) return bare;
    return std::meta::dealias(
        std::meta::substitute(^^core::Box, {::foundation::reflect::template_argument_at(bare, 0)}));
}
// The object of a Box, of its word and of its cell, and each other type itself.
[[nodiscard]] consteval std::meta::info object_of_(std::meta::info bare) {
    std::meta::info const box = box_of_word_(bare);
    if (!std::meta::is_class_type(box) || !std::meta::has_template_arguments(box)
        || std::meta::template_of(box) != ^^core::Box) {
        return box;
    }
    return std::meta::remove_cv(std::meta::dealias(::foundation::reflect::template_argument_at(box, 0)));
}

[[nodiscard]] consteval std::meta::info bare_of_(std::meta::info type) {
    return std::meta::remove_cv(std::meta::dealias(type));
}
[[nodiscard]] consteval bool is_class_or_union_type_(std::meta::info bare) {
    return std::meta::is_class_type(bare) || std::meta::is_union_type(bare);
}
// True for a pointer to an object, whose owner no type tells.
[[nodiscard]] consteval bool is_object_pointer_(std::meta::info bare) {
    return std::meta::is_pointer_type(bare) && !std::meta::is_function_type(std::meta::remove_pointer(bare));
}

// What stands around a type: the most rows of a block, or kNoRows, the content of the part that
// holds the type, or a null reflection, and the count of the blocks around it.
struct Around final {
    std::size_t rows = kNoRows;
    std::meta::info content{};
    std::size_t nesting = 0;
};

template <class T, std::size_t Rows, std::meta::info Content, std::size_t Nesting>
[[nodiscard]] consteval MemoryAnswer read_memory_();

// The kept answer of one class, with what stands around it.
template <class T, std::size_t Rows, std::meta::info Content, std::size_t Nesting>
inline constexpr MemoryAnswer kept_memory_v = read_memory_<T, Rows, Content, Nesting>();

// The answer of a held type in the class holder.  The content of the part around it counts in
// the places of that part, and not here.
[[nodiscard]] consteval MemoryAnswer memory_of_held_(std::meta::info type, Around around, std::meta::info holder) {
    std::meta::info const bare = box_of_word_(bare_of_(type));
    if (std::meta::is_array_type(bare)) {
        return times_(memory_of_held_(std::meta::remove_extent(bare), around, holder), std::meta::extent(bare), holder);
    }
    if (is_object_pointer_(bare)) return MemoryAnswer{.gap = WalkGap::raw_pointer, .culprit = holder};
    if (!is_class_or_union_type_(bare) || bare == around.content) return MemoryAnswer{};
    if (around.nesting > kMostNesting) return MemoryAnswer{.gap = WalkGap::nests_too_deep, .culprit = bare};
    return std::meta::extract<MemoryAnswer const&>(std::meta::substitute(
        ^^kept_memory_v, {bare, std::meta::reflect_constant(around.rows), std::meta::reflect_constant(around.content),
                          std::meta::reflect_constant(around.nesting)}));
}

// A state whose storage facts give the bytes of its one block: a constant layout, or the slots
// of a count of rows.
template <class State>
concept OneConstantBlock = core::detail::ConstantStorage<typename State::facts> && core::detail::ShowsOneBlock<State>;
template <class State>
concept KeepsEachElement = requires(core::ElementCount rows) {
    { State::slots_for(rows) } noexcept -> std::same_as<core::ElementCount>;
};
template <class State>
concept EndsSingleElements = requires(core::ElementCount rows) {
    { State::freed_slots_for(rows) } noexcept -> std::same_as<core::ElementCount>;
};
template <class State>
concept OneBlockOfRows = core::detail::ShowsOneBlock<State> && (KeepsEachElement<State> || EndsSingleElements<State>);

// The slots of the one block of the state with at most rows elements.
template <OneBlockOfRows State>
[[nodiscard]] consteval core::ElementCount slots_of_rows_(core::ElementCount rows) {
    if constexpr (KeepsEachElement<State>) {
        return State::slots_for(rows);
    } else {
        return State::freed_slots_for(rows);
    }
}

// The slots of the block of a state, and the bytes of its layout.  No block has more slots than
// the largest layout has bytes, so a larger count of rows gets no arithmetic.
struct BlockSize final {
    std::size_t slots = 0;
    std::size_t bytes = 0;
    WalkGap gap = WalkGap::none;
};
template <class State, std::size_t Rows>
[[nodiscard]] consteval BlockSize size_of_block_() {
    using Facts = typename State::facts;
    if constexpr (OneConstantBlock<State>) {
        std::size_t const bytes = Facts::layout.bytes().raw();
        if constexpr (std::is_void_v<typename Facts::element>) {
            return BlockSize{.bytes = bytes};
        } else {
            return BlockSize{.slots = bytes / sizeof(typename Facts::element), .bytes = bytes};
        }
    } else if constexpr (!OneBlockOfRows<State>) {
        return BlockSize{.gap = WalkGap::no_slots};
    } else if constexpr (Rows == kNoRows) {
        return BlockSize{.gap = WalkGap::no_rows};
    } else if constexpr (Rows > kMaxBlockBytes) {
        return BlockSize{.gap = WalkGap::too_large};
    } else {
        constexpr core::ElementCount slots = slots_of_rows_<State>(core::ElementCount{Rows});
        if (Facts::count::check(slots.raw()).is_none()) return BlockSize{.gap = WalkGap::too_large};
        return BlockSize{.slots = slots.raw(), .bytes = Facts::bytes_of(slots).raw()};
    }
}

// The answer of the state of an owner: the bytes of its block, and the blocks of the elements in
// its slots.
template <class State, std::size_t Rows, std::meta::info Content, std::size_t Nesting>
[[nodiscard]] consteval MemoryAnswer memory_of_block_() {
    constexpr BlockSize size = size_of_block_<State, Rows>();
    if constexpr (size.gap != WalkGap::none) {
        return MemoryAnswer{.gap = size.gap, .culprit = ^^State};
    } else {
        MemoryAnswer const block = answer_of_(MemoryBound{.heap = block_bytes(core::ByteCount{size.bytes})}, ^^State);
        using Element = typename State::facts::element;
        if constexpr (std::is_void_v<Element>) {
            return block;
        } else {
            Around const around{.rows = Rows, .content = Content, .nesting = Nesting + 1};
            return add_(block, times_(memory_of_held_(^^Element, around, ^^State), size.slots, ^^State), ^^State);
        }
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
        if (part.has(core::detail::PartFact::was_reference) || is_cursor_of_an_owner_<T>(part.type)) continue;
        answer = add_(answer, memory_of_held_(part.type, around, ^^T), ^^T);
    }
    return answer;
}

// The contents that a part has room for: its places, and the empty places that it keeps.
template <StatesPlaces Part>
[[nodiscard]] consteval std::size_t room_of_() {
    PlaceFacts const facts = Part::place_facts();
    return core::strict_add(facts.places.raw(), facts.kept_empty.raw());
}

// The blocks of a part that states its places, with those of its contents.  Its members and the
// parts that it wraps hold the same contents, so each content counts one time: by the places of
// the outer part, or by what stands inside when that is more.
template <StatesPlaces T, std::size_t Rows, std::meta::info Content, std::size_t Nesting>
[[nodiscard]] consteval MemoryAnswer memory_of_part_() {
    constexpr std::meta::info own = box_of_word_(bare_of_(^^typename T::value_type));
    MemoryAnswer const inside = memory_of_parts_<T>(Around{.rows = Rows, .content = Content, .nesting = Nesting});
    if constexpr (own == Content) {
        return inside;
    } else {
        MemoryAnswer const contents =
            times_(memory_of_held_(own, Around{.nesting = Nesting + 1}, ^^T), room_of_<T>(), ^^T);
        MemoryAnswer const rest = memory_of_parts_<T>(Around{.rows = Rows, .content = own, .nesting = Nesting});
        return larger_(add_(contents, rest, ^^T), inside);
    }
}

// The walk of one class (blocks).  Complexity: linear in the bases and the members of the
// class, and one read of the kept answer of each.
template <class T, std::size_t Outer, std::meta::info Content, std::size_t Nesting>
[[nodiscard]] consteval MemoryAnswer read_memory_() {
    constexpr ClassKind kind = class_kind_v<T>;
    if constexpr (kind.kind == HeldKind::sum) {
        Around const around{.rows = Outer, .content = Content, .nesting = Nesting};
        MemoryAnswer answer{};
        for (std::size_t index = 0; index < core::detail::sum_alternative_count_at(^^T); ++index) {
            answer = larger_(answer, memory_of_held_(core::detail::sum_alternative_at(^^T, index), around, ^^T));
        }
        return answer;
    } else if constexpr (kind.kind == HeldKind::block) {
        return memory_of_block_<T, Outer, Content, Nesting>();
    } else if constexpr (wrong_statement_of_<T>() != WalkGap::none) {
        return MemoryAnswer{.gap = kind.gap, .culprit = ^^T};
    } else if constexpr (own_statements_v<T>.has_memory) {
        return answer_of_(T::most_memory(), ^^T);
    } else {
        constexpr std::size_t rows = [] consteval {
            if constexpr (own_statements_v<T>.has_rows) return T::most_rows.raw();
            return Outer;
        }();
        if constexpr (own_statements_v<T>.has_rows && rows == kNoRows) {
            return MemoryAnswer{.gap = WalkGap::zero_rows, .culprit = ^^T};
        } else if constexpr (own_statements_v<T>.has_heap_bytes) {
            if constexpr (rows == kNoRows) {
                return MemoryAnswer{.gap = WalkGap::no_rows, .culprit = ^^T};
            } else if constexpr (rows > kMaxBlockBytes) {
                return MemoryAnswer{.gap = WalkGap::too_large, .culprit = ^^T};
            } else {
                return answer_of_(MemoryBound{.heap = T::most_heap_bytes(core::ElementCount{rows})}, ^^T);
            }
        } else if constexpr (kind.kind == HeldKind::unknown) {
            return MemoryAnswer{.gap = kind.gap, .culprit = ^^T};
        } else if constexpr (kind.kind == HeldKind::borrow) {
            return MemoryAnswer{};
        } else if constexpr (own_statements_v<T>.has_places) {
            return memory_of_part_<T, rows, Content, Nesting>();
        } else {
            return memory_of_parts_<T>(Around{.rows = rows, .content = Content, .nesting = Nesting});
        }
    }
}

template <class T, std::meta::info Content, std::size_t Nesting>
[[nodiscard]] consteval SlotAnswer read_slots_();

template <class T, std::meta::info Content, std::size_t Nesting>
inline constexpr SlotAnswer kept_slots_v = read_slots_<T, Content, Nesting>();

// The slots for a content in one held type of the class holder (count_slots_of).
[[nodiscard]] consteval SlotAnswer slots_in_(std::meta::info content, std::meta::info type, std::size_t nesting,
                                             std::meta::info holder) {
    std::meta::info const bare = bare_of_(type);
    if (std::meta::is_array_type(bare)) {
        return times_(slots_in_(content, std::meta::remove_extent(bare), nesting, holder), std::meta::extent(bare),
                      holder);
    }
    if (object_of_(bare) == object_of_(content)) return SlotAnswer{.amount = HandAmount{1}};
    if (is_object_pointer_(bare)) return SlotAnswer{.gap = WalkGap::raw_pointer, .culprit = holder};
    if (!is_class_or_union_type_(bare)) return SlotAnswer{};
    if (nesting > kMostNesting) return SlotAnswer{.gap = WalkGap::nests_too_deep, .culprit = bare};
    return std::meta::extract<SlotAnswer const&>(std::meta::substitute(
        ^^kept_slots_v, {bare, std::meta::reflect_constant(content), std::meta::reflect_constant(nesting)}));
}

// The slots in the elements of the block of an owner.  A count of the run time has no bound
// here, because a hand states no most rows.
template <class State, std::meta::info Content, std::size_t Nesting>
[[nodiscard]] consteval SlotAnswer slots_in_block_() {
    using Element = typename State::facts::element;
    if constexpr (std::is_void_v<Element>) {
        return SlotAnswer{};
    } else {
        SlotAnswer const one = slots_in_(Content, ^^Element, Nesting + 1, ^^State);
        if (one.has_number() && one.amount.slots == 0) return one;
        if constexpr (OneConstantBlock<State>) {
            return times_(one, size_of_block_<State, kNoRows>().slots, ^^State);
        } else {
            return SlotAnswer{.gap = WalkGap::run_in_hand, .culprit = ^^State};
        }
    }
}

// The walk of one class (count_slots_of).  Complexity: as for read_memory_.
template <class T, std::meta::info Content, std::size_t Nesting>
[[nodiscard]] consteval SlotAnswer read_slots_() {
    constexpr ClassKind kind = class_kind_v<T>;
    SlotAnswer answer{};
    if constexpr (kind.kind == HeldKind::sum) {
        for (std::size_t index = 0; index < core::detail::sum_alternative_count_at(^^T); ++index) {
            answer = larger_(answer, slots_in_(Content, core::detail::sum_alternative_at(^^T, index), Nesting, ^^T));
        }
    } else if constexpr (kind.kind == HeldKind::block) {
        answer = slots_in_block_<T, Content, Nesting>();
    } else if constexpr (kind.kind == HeldKind::unknown) {
        answer = SlotAnswer{.gap = kind.gap, .culprit = ^^T};
    } else if constexpr (kind.kind == HeldKind::parts) {
        core::detail::TypeParts const& parts = core::detail::held_parts_v<T>;
        core::detail::PartRun const run = parts.run();
        for (std::size_t index = 0; index < parts.size; ++index) {
            core::detail::TypePart const part = run[index];
            if (part.has(core::detail::PartFact::was_reference) || is_cursor_of_an_owner_<T>(part.type)) continue;
            answer = add_(answer, slots_in_(Content, part.type, Nesting, ^^T), ^^T);
        }
        if constexpr (own_statements_v<T>.has_places) {
            SlotAnswer const one = slots_in_(Content, ^^typename T::value_type, Nesting + 1, ^^T);
            answer = larger_(answer, times_(one, room_of_<T>(), ^^T));
        }
    }
    return answer;
}

// Stops the build with the reason of a gap.  The assertion after a call names the class.
template <WalkGap Gap>
consteval void explain_gap_() {
    static_assert(
        Gap != WalkGap::no_rows,
        "a block of this type has a count of the run time, and no class around it states the most rows.  State "
        "most_rows in the class that holds the block, or most_memory() in a class around it");
    static_assert(Gap != WalkGap::zero_rows, "most_rows is zero, so it bounds no block.  State a count above zero");
    static_assert(
        Gap != WalkGap::no_slots,
        "the state of this owner gives no slots for a count of rows, as for an owner that grows or that holds "
        "some blocks.  State most_memory() in the class that holds the owner");
    static_assert(Gap != WalkGap::wrong_rows,
                  "this class declares most_rows in a wrong form.  Write `static constexpr ElementCount most_rows{N};` "
                  "in the public part of the class");
    static_assert(Gap != WalkGap::wrong_memory,
                  "this class declares most_memory in a wrong form.  Write `static consteval MemoryBound most_memory() "
                  "noexcept` in the public part of the class");
    static_assert(Gap != WalkGap::wrong_heap_bytes,
                  "this class declares most_heap_bytes in a wrong form.  Write `static consteval ByteCount "
                  "most_heap_bytes(ElementCount rows) noexcept` in the public part of the class");
    static_assert(
        Gap != WalkGap::wrong_places,
        "this class declares place_facts, but it does not satisfy StatesPlaces.  Give it value_type, a count of "
        "places above zero, and no_loss or drops() when a start can lose a content");
    static_assert(
        Gap != WalkGap::releases_itself,
        "this owner releases its resource itself, so its facts name no bytes.  State most_memory() in the class "
        "that holds the owner");
    static_assert(
        Gap != WalkGap::hidden_release,
        "the destructor of this class has a body, which can give a block back that no part shows.  When the body "
        "ends only the parts of the class, give the class the mark [[= "
        "::foundation::core::ends_only_its_parts{}]].  Else state most_memory()");
    static_assert(Gap != WalkGap::hidden_state,
                  "reflection does not show the state of this class.  Hold a named class with named members");
    static_assert(
        Gap != WalkGap::raw_pointer,
        "this class holds a pointer to an object, and no type tells who owns the object.  Hold a Box or a Ref, "
        "or state most_memory()");
    static_assert(Gap != WalkGap::nests_too_deep,
                  "this class holds itself through a block, or it nests deeper than 32 blocks, so no count of blocks "
                  "bounds it.  State most_memory() in the class");
    static_assert(Gap != WalkGap::too_large,
                  "the rows or the bytes of this class are more than a layout holds.  State a smaller count");
    static_assert(Gap != WalkGap::run_in_hand,
                  "the hand holds a run of contents whose count comes at run time.  Hold them in a FixedList, or in a "
                  "part that states its places");
}

}  // namespace detail

template <class T>
inline constexpr detail::MemoryAnswer memory_answer_v = detail::memory_of_held_(^^T, detail::Around{}, ^^T);

// A type whose blocks each have a bound (number or refusal).
template <class T>
concept HasMemoryBound = memory_answer_v<T>.has_number();

// The most memory of the blocks of a T, at each depth.  A T with no bound stops the build: the
// first message tells the reason, and the second one names the class.
template <class T>
[[nodiscard]] consteval MemoryBound most_memory_of() noexcept {
    if constexpr (!HasMemoryBound<T>) {
        detail::explain_gap_<memory_answer_v<T>.gap>();
        static_assert(HasMemoryBound<T>, std::meta::display_string_of(memory_answer_v<T>.culprit));
    }
    return memory_answer_v<T>.amount;
}

// The slots for a T among the members of Hand: what the holder of a Hand has in hand at
// one time.  A sum has the slots of its largest alternative.  A Hand with a member that the walk
// does not know stops the build, as most_memory_of does.
template <class T, class Hand>
[[nodiscard]] consteval core::ElementCount count_slots_of() noexcept {
    constexpr detail::SlotAnswer answer = detail::slots_in_(detail::bare_of_(^^T), ^^Hand, 0, ^^Hand);
    if constexpr (!answer.has_number()) {
        detail::explain_gap_<answer.gap>();
        static_assert(answer.has_number(), std::meta::display_string_of(answer.culprit));
    }
    return core::ElementCount{answer.amount.slots};
}

namespace detail {

template <class T, class Held>
[[nodiscard]] consteval bool holds_no_() noexcept {
    constexpr SlotAnswer answer = slots_in_(bare_of_(^^Held), ^^T, 0, ^^T);
    return answer.has_number() && answer.amount.slots == 0;
}

}  // namespace detail

// True when no value of a T holds a Held, at any depth of its members and its blocks.  A T with a
// member that the walk does not know gives false, so a gate that asks this fails closed.
template <class T, class Held>
concept HoldsNo = detail::holds_no_<T, Held>();

namespace detail {

// The slots of the hands of one class, or of the hands of some threads.
template <class T, class Hand>
struct HandSlots final {
    static constexpr std::size_t count = count_slots_of<T, Hand>().raw();
    static constexpr bool tells_threads = false;
};
template <class T, class Hand, std::size_t Count>
struct HandSlots<T, EachOf<Hand, Count>> final {
    static constexpr std::size_t count = core::strict_mul(count_slots_of<T, Hand>().raw(), Count);
    static constexpr bool tells_threads = true;
};
// A limit holds no content.
template <class T, class Limit>
struct HandSlots<T, SharedLimit<Limit>> final {
    static constexpr std::size_t count = 0;
    static constexpr bool tells_threads = false;
};

template <class Hand>
inline constexpr bool is_shared_limit_v = false;
template <class Limit>
inline constexpr bool is_shared_limit_v<SharedLimit<Limit>> = true;

// The most rows of the contents of the class Object by one hand: those of a SharedLimit of the
// limit that the class names, or of a class that derives from it, and kNoRows for each other hand.
template <class Object, class Hand>
inline constexpr std::size_t shared_rows_v = kNoRows;
template <class Object, StatesMostRows Limit>
    requires std::is_base_of_v<typename Object::shares_limit_of, Limit>
inline constexpr std::size_t shared_rows_v<Object, SharedLimit<Limit>> = Limit::most_rows.raw();

// The object of a content: the T of a Box<T>, and each other content itself.
template <class Content>
using ObjectOf = [:object_of_(bare_of_(^^Content)):];

// True for the object of a content whose class names a shared limit itself.
template <class Object>
[[nodiscard]] consteval bool names_shared_limit_() {
    if constexpr (std::is_class_v<Object>) {
        return own_statements_v<Object>.has_shared_limit;
    } else {
        return false;
    }
}

// The blocks of a part and of Count contents that hold at most Rows rows together: the blocks of
// the part with no content, the Box of each content, and the bytes that the content states.
template <class Part, class Content, std::size_t Count, std::size_t Rows>
[[nodiscard]] consteval MemoryAnswer memory_with_shared_limit_() {
    using Object = ObjectOf<Content>;
    MemoryAnswer const part = memory_of_parts_<Part>(Around{.content = box_of_word_(bare_of_(^^Content))});
    std::size_t const box = std::is_same_v<Object, Content> ? 0 : block_bytes(core::ByteCount{sizeof(Object)}).raw();
    core::ByteCount const held = Object::most_shared_heap_bytes(core::ElementCount{Rows}, core::ElementCount{Count});
    MemoryBound const contents{.heap = core::ByteCount{core::strict_add(core::strict_mul(box, Count), held.raw())}};
    return add_(part, answer_of_(contents, ^^Object), ^^Part);
}

// True when a content holds a block of its own, or one that the walk cannot bound.
template <class Content>
[[nodiscard]] consteval bool holds_memory_() {
    if constexpr (names_shared_limit_<ObjectOf<Content>>()) {
        return true;
    } else {
        constexpr MemoryAnswer answer = memory_answer_v<Content>;
        return !answer.has_number() || answer.amount != MemoryBound{};
    }
}

}  // namespace detail

// The bound of a part whose sides have the classes Hands in hand (part).  With contents that hold no
// memory, a part needs no hand, and the bound is the one of the part alone.  A side with many threads
// gives EachOf of its hand and of the count of its threads.  Contents that share a limit need that
// limit among the hands (shared limit).  A borrow of a part holds no content, and a derived class
// states no places, so the caller names the part itself.
template <StatesPlaces Part, class... Hands>
[[nodiscard]] consteval PartBound bound_part() noexcept {
    static_assert(detail::own_statements_v<Part>.has_places,
                  "bound_part: this type inherits the facts of a part.  Name the part itself");
    static_assert(detail::class_kind_v<Part>.kind != detail::HeldKind::borrow,
                  "bound_part: this type borrows a part, and holds none of its contents.  Name the part");
    using Content = typename Part::value_type;
    constexpr PlaceFacts facts = Part::place_facts();
    static_assert(sizeof...(Hands) == 0 || (facts.starters == SideCount::one && facts.enders == SideCount::one)
                      || (detail::HandSlots<Content, Hands>::tells_threads || ...),
                  "bound_part: many threads start or end the contents of this part, and each one has a hand.  Give "
                  "EachOf<Hand, Count> with the count of the threads for that side");
    static_assert(facts.in_hand == HandCount::in_places
                      || (std::size_t{0} + ... + std::size_t{!detail::is_shared_limit_v<Hands>}) >= 2
                      || !detail::holds_memory_<Content>(),
                  "bound_part: the contents of this part hold memory, and a side takes it along when it has one in "
                  "hand.  Name the class of what each side has in hand, one for each side, and EmptyHand for a side "
                  "that never has one");
    constexpr std::size_t in_hand = [] consteval {
        std::size_t slots = 0;
        ((slots = core::strict_add(slots, detail::HandSlots<Content, Hands>::count)), ...);
        return slots;
    }();
    constexpr std::size_t contents = core::strict_add(detail::room_of_<Part>(), in_hand);
    using Object = detail::ObjectOf<Content>;
    if constexpr (!detail::names_shared_limit_<Object>()) {
        static_assert(!(detail::is_shared_limit_v<Hands> || ...),
                      "bound_part: the contents of this part name no shared limit, so the limit bounds none of their "
                      "blocks.  Name it as shares_limit_of in the class of the content");
        return PartBound{.contents = core::ElementCount{contents},
                         .memory =
                             most_memory_of<Part>() + most_memory_of<Content>().times(core::ElementCount{in_hand})};
    } else if constexpr (!detail::StatesSharedLimit<Object>) {
        static_assert(
            detail::StatesSharedLimit<Object>,
            "bound_part: the contents name shares_limit_of in a wrong form.  Name a limit with most_rows, and "
            "write `static consteval ByteCount most_shared_heap_bytes(ElementCount rows, ElementCount "
            "contents) noexcept`, both in the public part of the class");
        return PartBound{};
    } else {
        constexpr std::size_t rows = [] consteval {
            std::size_t most = detail::kNoRows;
            ((most = core::max(most, detail::shared_rows_v<Object, Hands>)), ...);
            return most;
        }();
        if constexpr (rows == detail::kNoRows) {
            static_assert(rows != detail::kNoRows,
                          "bound_part: the contents of this part share a limit, and the caller gives no such limit.  "
                          "Give SharedLimit with the type of the object that counts the rows");
            return PartBound{};
        } else {
            constexpr detail::MemoryAnswer shared = detail::memory_with_shared_limit_<Part, Content, contents, rows>();
            if constexpr (!shared.has_number()) {
                detail::explain_gap_<shared.gap>();
                static_assert(shared.has_number(), std::meta::display_string_of(shared.culprit));
            }
            return PartBound{.contents = core::ElementCount{contents}, .memory = shared.amount};
        }
    }
}

}  // namespace foundation::alloc
