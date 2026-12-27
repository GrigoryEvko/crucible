#pragma once

// The ring of a wire: one producer and one consumer, and the layout that is faster for
// the traffic, the size of the item and the count of the cells.
//
//   WireRing<T, Capacity, Owner, Traffic>   the ring
//   takes_stream_ring<T, Capacity>          true when the ring of a stream is a StreamRing
//   item_stream                             the annotation of the tag of a wire that
//                                           carries a stream
//   traffic_of<Tag>                         the traffic that a tag states
//
// Traffic
//   In a stream the producer sends its items and waits for no answer.  In a dialog each side
//   waits for one item and answers with one item.  The two want different layouts.  The ring
//   over lines of items (fixy/concurrent/StreamRing.h) gives a stream the higher rate, and
//   it can make a trip of a dialog longer than the ring with two published indexes
//   (fixy/concurrent/SpscRing.h) does.  No type shows which traffic comes, so the program
//   states it at the tag of the channel:
//
//       struct[[= ::fixy::concurrent::item_stream{}]] SampleTag {};
//
//   Put this mark on a tag when the consumer only takes the items and nobody waits for an
//   answer.  It helps a wire that sends small items as fast as its producer can.  A wire
//   that sends one Box for a batch of work, such as those of the background pipeline, sends
//   some ten thousand items a second, and no ring limits it.
//
//   A wire whose tag states nothing keeps the SpscRing, so no user gets a slower answer in
//   silence.  A dialog of two threads that speak in turn takes neither ring: the wire of
//   turns (fixy/concurrent/TurnWire.h) brings each message after one trip of a line.
//
// Choice
//   The ring of a stream is a StreamRing for items of 8 bytes in 64 to 1024 cells, for items of
//   16 bytes in 256 cells or more, and for items of 24 bytes in 64 cells or more.  Each other
//   wire takes the SpscRing: larger items, the sizes and the capacities with no measure, and a
//   value that no line holds, such as a signal or an Option (StreamLineValue of
//   foundation/core/StreamLines.h).
//
//   In a larger ring of 8-byte items the StreamRing still wins each row of single pops, and it
//   loses rows of visits and of batches.  Two cores of one L3 group of an EPYC 9754 gave, in M
//   items/s for a StreamRing against an SpscRing:
//     - 2048 cells: 650 against 200 with single pops, and 780 against 940 with visits of pushes
//       of 64.
//     - 4096 cells: 240 against 87 with single pops, 467 against 426 with pushes of 16, and
//       358 against 396 with batches of 16.
//   The consumer adds its items up, and the one of the batches throws them away.
//   A program that pushes single items into so large a ring gains when it takes fewer cells.
//   At 16 and 24 bytes the StreamRing won each row up to 4096 cells.
//
// Most items
//   Each layout takes a push whenever fewer than Capacity items wait.  An SpscRing refuses
//   each push past Capacity items.  A StreamRing can take the items of one line more,
//   because its producer sees the pops of a line late.  most_items of a ring is the most
//   items that wait in it at one time.  A program that sizes a pool by the items in a wire
//   reads most_items and not the capacity.
//
// Doors
//   Both rings take the same proofs and have the same doors for a push, a pop, a batch, a
//   visit in place, the open of a side and the end of a consumer.  A holder of a consumer
//   position gives it back with end_consumer_proven.  A StreamRing publishes there the
//   pops that no publish showed, and an SpscRing has none.

#include <fixy/concurrent/RingValue.h>
#include <fixy/concurrent/SpscRing.h>
#include <fixy/concurrent/StreamRing.h>

#include <foundation/core/StreamLines.h>
#include <foundation/reflect/Annotation.h>

#include <cstddef>
#include <cstdint>
#include <meta>

namespace fixy::concurrent {

// The traffic of a wire (the traffic).
enum class WireTraffic : std::uint8_t {
    unstated = 0,
    stream = 1,
};

// The annotation of the tag of a wire whose producer waits for no answer.
struct item_stream final {};

namespace detail {

// The traffic that the definition of a tag states.  Complexity: linear in its annotations.
[[nodiscard]] consteval WireTraffic traffic_of_tag_(std::meta::info tag) {
    std::meta::info const type = std::meta::dealias(tag);
    bool const is_stream =
        std::meta::is_class_type(type) && ::foundation::reflect::carries_annotation(type, ^^item_stream);
    return is_stream ? WireTraffic::stream : WireTraffic::unstated;
}

}  // namespace detail

// A tag that has only a declaration does not compile here, because its definition can come
// later and state a stream.
template <class Tag>
    requires(std::meta::is_complete_type(^^Tag))
inline constexpr WireTraffic traffic_of = detail::traffic_of_tag_(^^Tag);

// The choice of the layout for a stream (the choice).
template <RingValue T, std::size_t Capacity>
inline constexpr bool takes_stream_ring =
    ::foundation::core::StreamLineValue<T, stream_count_place<T>>
    && ((sizeof(T) == 8 && Capacity >= 64 && Capacity <= 1024) || (sizeof(T) == 16 && Capacity >= 256)
        || (sizeof(T) == 24 && Capacity >= 64));

namespace detail {

template <class T, std::size_t Capacity, class Owner, WireTraffic Traffic>
struct WireRingOf {
    using type = SpscRing<T, Capacity, Owner>;
};
template <class T, std::size_t Capacity, class Owner>
    requires takes_stream_ring<T, Capacity>
struct WireRingOf<T, Capacity, Owner, WireTraffic::stream> {
    using type = StreamRing<T, Capacity, Owner>;
};

}  // namespace detail

template <RingValue T, std::size_t Capacity, class Owner, WireTraffic Traffic = WireTraffic::unstated>
using WireRing = typename detail::WireRingOf<T, Capacity, Owner, Traffic>::type;

}  // namespace fixy::concurrent
