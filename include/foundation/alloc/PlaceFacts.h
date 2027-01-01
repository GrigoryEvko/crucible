#pragma once

// The facts of a part that holds contents in places, such as a ring, a channel, an arena
// or a pool (one machine for regions, channels and queues of misc/LIFETIME.md).
//
//   SideCount            one thread on a side of a part, or many
//   EndOrder             the order in which the contents of a part end
//   FullAnswer           what a start does when no place is empty
//   NoLoss               why a start with no empty place loses nothing
//   HandCount            where a content counts while a side has it in hand
//   MemoryBound          the most bytes of blocks of the heap, and of own pages
//   PlaceFacts           the facts of a part
//   StatesPlaces<Part>   a part that states its facts, with a bound of its places
//   PartBound            the most contents of a part, and the most memory of it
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
// Bytes
//   The facts name no byte.  The bytes of a content come from its type
//   (foundation/alloc/Demand.h), so a part that states its facts reads no reflection,
//   and the facts cost its includers almost nothing.

#include <foundation/core/Arithmetic.h>
#include <foundation/core/Quantity.h>

#include <concepts>
#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The threads of one side of a part.  Many threads that start are a merge: the schedule
// decides the order of the contents.
enum class SideCount : std::uint8_t {
    one = 0,
    many = 1,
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
    HandCount in_hand = HandCount::beside_places;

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

}  // namespace detail

// A part that states its content and its facts (the statement): its places have a bound
// above zero, no side holds back more than the part has, and a part whose start can lose
// a content names the loss.
template <class Part>
concept StatesPlaces = requires {
    typename Part::value_type;
    { Part::place_facts() } noexcept -> std::same_as<PlaceFacts>;
    requires Part::place_facts().places > core::ElementCount{std::size_t{0}};
    requires Part::place_facts().held_by_starter <= Part::place_facts().places;
    requires Part::place_facts().held_by_ender <= Part::place_facts().places;
    requires !detail::can_lose_(Part::place_facts().when_full) || detail::NamesItsLoss<Part>;
};

}  // namespace foundation::alloc
