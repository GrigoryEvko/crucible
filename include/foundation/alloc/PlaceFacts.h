#pragma once

// The facts of a part that holds contents in places, such as a ring, a channel, an arena
// or a pool (one machine for regions, channels and queues of misc/LIFETIME.md).
//
//   SideCount            one thread on a side of a part, many, or many that each read all
//   EndOrder             the order in which the contents of a part end
//   FullAnswer           what a start does when no place is empty
//   NoLoss               why a start with no empty place loses nothing
//   HandCount            where a content counts while a side has it in hand
//   MemoryBound          the most bytes of blocks of the heap, and of own pages
//   PlaceFacts           the facts of a part
//   StatesPlaces<Part>   a part that states its facts, with a bound of its places
//   StatesPlacesOfSize<Part>
//                        a part that states its facts for a size that its mint takes
//   PartWithin<Part, Owner>
//                        such a part, with the largest size that its owner states
//   PartBound            the most contents of a part, and the most memory of it
//   StatesSureRoom<Channel>
//                        a channel that tells how many contents one starting thread always gets in
//   sure_room_of<Channel>()
//                        that count
//   sure_room_or<Channel>(stated)
//                        that count, or a stated number for a channel that does not tell it
//   StatesKeptContents<Channel>
//                        a cell whose start waits for nothing and ends the oldest content
//   kept_contents_of<Channel>()
//                        the contents that such a cell holds
//
// Place
//   A side starts a content in an empty place, and a side ends it.  The place is then
//   empty again.  A part has a largest number of contents, and that number is a bound
//   and no estimate.  A part that cannot say one does not satisfy StatesPlaces.
//
// Statement
//   A part states its facts in one function of its class:
//
//       using value_type = Item;
//       static consteval PlaceFacts place_facts() noexcept;
//
//   value_type is the content.  A template of parts, such as the channels, states the
//   function one time, and its arguments give the numbers.  So no code writes the facts
//   of a part by hand beside the part.
//
//   A start that refuses, or that ends the oldest content, can lose a content.  Such a
//   part also states what its reader loses, in one of two forms:
//
//       static constexpr NoLoss no_loss = NoLoss::starter_keeps_content;
//       std::uint64_t drops() const noexcept;
//
//   The first form tells why no content is lost.  The second one gives the count of
//   the lost contents.
//
// Size of the mint
//   The mint of some parts takes a size, such as the lanes of a merge or the slots of a slot
//   map.  The type of such a part has no number, so the part states its facts for a size:
//
//       using place_size = LaneCount;
//       static constexpr PlaceFacts place_facts_of(LaneCount lanes) noexcept;
//
//   A program can call the function with a size that only the run knows.  Where the owner of the
//   part states the largest size that it gives the mint, PartWithin is the part with a bound.
//
// Bytes
//   The facts name no byte.  The bytes of a content come from its type
//   (foundation/alloc/Demand.h), so a part that states its facts reads no reflection,
//   and the facts cost its includers almost nothing.

#include <foundation/core/Arithmetic.h>
#include <foundation/core/Number.h>
#include <foundation/core/Quantity.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// The threads of one side of a part.  Many threads that start are a merge: the schedule
// decides the order of the contents.
enum class SideCount : std::uint8_t {
    one = 0,
    many = 1,
    // Each thread of the side reads each content, as the consumers of a broadcast do.  A place is empty
    // again when the last of them passed it.  Only a side that ends contents has this count.
    each = 2,
};

// The order in which the contents end.  A part states the strongest order that is true.
enum class EndOrder : std::uint8_t {
    // All contents end at one time, such as the runs of an epoch.
    together = 0,
    first_in_first_out = 1,
    last_in_first_out = 2,
    // Each content ends at a time of its own.
    none = 3,
};

// What a start does when no place is empty.
enum class FullAnswer : std::uint8_t {
    waits = 0,
    refuses = 1,
    // The part takes storage for more places, up to its largest number.
    grows = 2,
    ends_oldest = 3,
};

// Why a start with no empty place loses nothing.
enum class NoLoss : std::uint8_t {
    // The side that starts gets the content back, or it never gave it.
    starter_keeps_content = 0,
};

// Where a content counts while a side has it in hand, before its start or after its end.
enum class HandCount : std::uint8_t {
    // The places do not count it, such as a message that a receive took out of a channel.  So a bound of
    // the part needs the count of each side (bound_part of foundation/alloc/Demand.h).
    beside_places = 0,
    // The places count it, such as the chunk that a side of a loop of chunks fills or reads.
    in_places = 1,
};

// The most bytes of the blocks of a value: the blocks of the heap, and the own pages.
struct MemoryBound final {
    core::ByteCount heap{std::size_t{0}};
    core::ByteCount own_pages{std::size_t{0}};

    [[nodiscard]] constexpr core::ByteCount total() const noexcept {
        return core::ByteCount{core::strict_add(heap.raw(), own_pages.raw())};
    }
    // The bound of two values that live at one time.
    [[nodiscard]] friend constexpr MemoryBound operator+(MemoryBound left, MemoryBound right) noexcept {
        return MemoryBound{.heap = core::ByteCount{core::strict_add(left.heap.raw(), right.heap.raw())},
                           .own_pages = core::ByteCount{core::strict_add(left.own_pages.raw(), right.own_pages.raw())}};
    }
    // The bound of count values that live at one time.
    [[nodiscard]] constexpr MemoryBound times(core::ElementCount count) const noexcept {
        return MemoryBound{.heap = core::ByteCount{core::strict_mul(heap.raw(), count.raw())},
                           .own_pages = core::ByteCount{core::strict_mul(own_pages.raw(), count.raw())}};
    }
    // The bound of one of two values.
    [[nodiscard]] constexpr MemoryBound or_the_larger(MemoryBound other) const noexcept {
        return MemoryBound{.heap = heap < other.heap ? other.heap : heap,
                           .own_pages = own_pages < other.own_pages ? other.own_pages : own_pages};
    }
    [[nodiscard]] constexpr bool operator==(MemoryBound const&) const noexcept = default;
};

// The facts of a part.
struct PlaceFacts final {
    // The most contents that the part holds at one time.
    core::ElementCount places{std::size_t{0}};
    // The most empty places whose storage the part keeps for a later content, beside the
    // places of the count before.
    core::ElementCount kept_empty{std::size_t{0}};
    SideCount starters = SideCount::one;
    SideCount enders = SideCount::one;
    EndOrder order = EndOrder::none;
    FullAnswer when_full = FullAnswer::refuses;
    // What a side holds back between two calls of the part, or while a body of its caller
    // runs: the most contents that the starting side started and did not publish, and the
    // most ended places that the ending side did not give back.
    core::ElementCount held_by_starter{std::size_t{0}};
    core::ElementCount held_by_ender{std::size_t{0}};
    // The most places that one starting thread misses at a time when no body of the ending side runs
    // (the sure room): the places of the other starting threads, and the ended places that the
    // ending side gives back only at a later call.
    core::ElementCount missed_by_starter{std::size_t{0}};
    HandCount in_hand = HandCount::beside_places;

    // The sure room: a start finds an empty place while fewer contents than this count wait for
    // their end.  The ending side can hold back the other places while it waits for something else,
    // so a proof that a wait ends counts the sure room, and never the places.
    [[nodiscard]] constexpr core::ElementCount sure_room() const noexcept {
        return core::ElementCount{core::strict_sub(places.raw(), missed_by_starter.raw())};
    }
    [[nodiscard]] constexpr bool operator==(PlaceFacts const&) const noexcept = default;
};

// The bound of a part: its most contents, and the memory of the part with all of them
// (bound_part of foundation/alloc/Demand.h).
struct PartBound final {
    core::ElementCount contents{std::size_t{0}};
    MemoryBound memory{};
};

namespace detail {

// True when the part tells what its reader loses at a start with no empty place.
template <class Part>
concept NamesItsLoss = requires {
    { Part::no_loss } -> std::convertible_to<NoLoss>;
} || requires(Part const& part) {
    { part.drops() } noexcept -> std::same_as<std::uint64_t>;
};

// True for an answer that can lose a content.
[[nodiscard]] consteval bool can_lose_(FullAnswer answer) noexcept {
    return answer == FullAnswer::refuses || answer == FullAnswer::ends_oldest;
}

// True for facts that can be true of the part: its places have a bound above zero, no side holds
// back more than the part has, a starting thread has a sure place, one thread starts a content, and a
// part whose start can lose a content names the loss.
template <class Part>
[[nodiscard]] consteval bool can_be_true_of_(PlaceFacts const& facts) noexcept {
    return facts.places > core::ElementCount{std::size_t{0}} && facts.held_by_starter <= facts.places
        && facts.held_by_ender <= facts.places && facts.missed_by_starter < facts.places
        && facts.starters != SideCount::each && (!can_lose_(facts.when_full) || NamesItsLoss<Part>);
}

// The content of a part whose mint takes its size: its value_type, or the element_type of an owner of
// the base (foundation/core/Verbs.h).
template <class Part>
struct ContentOf final {};
template <class Part>
    requires requires { typename Part::value_type; }
struct ContentOf<Part> final {
    using type = typename Part::value_type;
};
template <class Part>
    requires(
        !requires { typename Part::value_type; } && requires { typename Part::element_type; })
struct ContentOf<Part> final {
    using type = typename Part::element_type;
};

// The type of the number of a size: the one below an enum class, or the one of a quantity.
template <class Size>
struct NumberOfSize final {};
template <class Size>
    requires std::is_enum_v<Size>
struct NumberOfSize<Size> final {
    using type = std::underlying_type_t<Size>;
};
template <core::QuantityUnit Unit, core::Integer Number>
struct NumberOfSize<core::Quantity<Unit, Number>> final {
    using type = Number;
};

}  // namespace detail

// A part that states its content and its facts (the statement), and the facts can be true of it.
template <class Part>
concept StatesPlaces = requires {
    typename Part::value_type;
    { Part::place_facts() } noexcept -> std::same_as<PlaceFacts>;
    requires detail::can_be_true_of_<Part>(Part::place_facts());
};

// A channel or a cell whose start waits for nothing: with no empty place it ends the oldest content,
// also one that nobody read.  Its facts tell it (FullAnswer::ends_oldest), or the constant
// kept_contents, which counts the contents that it holds.  The store of a flag is such a start.
template <class Channel>
concept StatesKeptContents =
    (StatesPlaces<Channel> && requires { requires Channel::place_facts().when_full == FullAnswer::ends_oldest; })
    || (!StatesPlaces<Channel> && requires {
           { Channel::kept_contents } -> std::convertible_to<std::size_t>;
       });

// The contents that such a cell holds.
template <StatesKeptContents Channel>
[[nodiscard]] consteval std::size_t kept_contents_of() noexcept {
    if constexpr (StatesPlaces<Channel>) {
        return Channel::place_facts().sure_room().raw();
    } else {
        return static_cast<std::size_t>(Channel::kept_contents);
    }
}

// A channel that tells the sure room of one starting thread: by its facts, or by the constant
// sure_room.  A start past this room waits, or its thread keeps the content.  So a cell whose start
// ends the oldest content has no sure room.  A channel whose mint takes its size has no facts of its
// type alone, but its sure room can be the same for each size, as for a ring of lanes.
template <class Channel>
concept StatesSureRoom = !StatesKeptContents<Channel> && (StatesPlaces<Channel> || requires {
    { Channel::sure_room } -> std::convertible_to<std::size_t>;
});

// The room that a proof of a wait counts for a channel: its sure room when the channel states its
// facts or the constant sure_room, and else the capacity that the caller read from it.
template <class Channel>
[[nodiscard]] consteval std::size_t sure_room_or(std::size_t stated) noexcept {
    if constexpr (!StatesSureRoom<Channel>) {
        return stated;
    } else if constexpr (StatesPlaces<Channel>) {
        return Channel::place_facts().sure_room().raw();
    } else {
        return static_cast<std::size_t>(Channel::sure_room);
    }
}

// The sure room that a channel or a cell states.
template <StatesSureRoom Channel>
[[nodiscard]] consteval std::size_t sure_room_of() noexcept {
    return sure_room_or<Channel>(0);
}

// A part whose mint takes its size (the size of the mint).
template <class Part>
concept StatesPlacesOfSize = requires(typename Part::place_size const& size) {
    typename detail::ContentOf<Part>::type;
    typename detail::NumberOfSize<typename Part::place_size>::type;
    { Part::place_facts_of(size) } noexcept -> std::same_as<PlaceFacts>;
};

// A class that states the most rows of what it builds (the rows of foundation/alloc/Demand.h).
template <class Owner>
concept StatesMostRows = requires {
    { Owner::most_rows } -> std::same_as<core::ElementCount const&>;
};

namespace detail {

template <StatesPlacesOfSize Part>
using number_of_size_t = typename NumberOfSize<typename Part::place_size>::type;

// True when the size of the part can hold the most rows of Owner.  The braces take a constant only when
// the number holds its value.  A cast would give a smaller size with no error, and the bound of the
// part would be too small.
template <class Part, class Owner>
concept SizeHoldsRowsOf =
    StatesPlacesOfSize<Part> && StatesMostRows<Owner> && requires { number_of_size_t<Part>{Owner::most_rows.raw()}; };

// The facts of a part with the largest size that Owner gives its mint.
template <class Part, class Owner>
    requires SizeHoldsRowsOf<Part, Owner>
[[nodiscard]] consteval PlaceFacts facts_within_() noexcept {
    return Part::place_facts_of(typename Part::place_size{number_of_size_t<Part>{Owner::most_rows.raw()}});
}

// The reason of a part that loses nothing, for a type around the part.  A part that waits or grows
// names none.
template <class Part>
struct LossOf {};
template <class Part>
    requires requires {
        { Part::no_loss } -> std::convertible_to<NoLoss>;
    }
struct LossOf<Part> {
    static constexpr NoLoss no_loss = Part::no_loss;
};

}  // namespace detail

// Such a part in the class Owner, which states the largest size that it gives the mint as its
// most_rows.  This type states its facts as a part of a fixed size does, so bound_part of
// foundation/alloc/Demand.h takes it.  Only the type has a use, and no code makes an object of it.  An
// owner whose most rows do not fit the size of the part gets no such type.
template <class Part, class Owner>
    requires detail::SizeHoldsRowsOf<Part, Owner>
          && (detail::can_be_true_of_<Part>(detail::facts_within_<Part, Owner>()))
struct PartWithin final : detail::LossOf<Part> {
    using value_type = typename detail::ContentOf<Part>::type;
    static constexpr core::ElementCount most_rows = Owner::most_rows;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept { return detail::facts_within_<Part, Owner>(); }

    Part part;
};

}  // namespace foundation::alloc
