#pragma once

// The ring of a wire: one producer and one consumer, and the layout that is faster for
// the size of the item and the count of the cells.
//
//   WireRing<T, Capacity, Owner>    the ring
//   takes_stream_ring<T, Capacity>  true when that ring is a StreamRing
//
// Choice
//   Items of 8, 16 and 24 bytes in a ring of 64 cells or more take the ring over lines of
//   items (fixy/concurrent/StreamRing.h).  Each other wire takes the ring with two
//   published indexes (fixy/concurrent/SpscRing.h): larger items, the sizes and the
//   capacities with no measure, and a value that no line holds, such as a signal or an
//   Option (StreamLineValue of foundation/core/StreamLines.h).  The size and the capacity
//   are parts of the type, so a program names no layout.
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

#include <cstddef>

namespace fixy::concurrent {

// The choice of the layout (the choice).
template <RingValue T, std::size_t Capacity>
inline constexpr bool takes_stream_ring = ::foundation::core::StreamLineValue<T, stream_count_place<T>>
                                       && (sizeof(T) == 8 || sizeof(T) == 16 || sizeof(T) == 24) && Capacity >= 64;

namespace detail {

template <class T, std::size_t Capacity, class Owner>
struct WireRingOf {
    using type = SpscRing<T, Capacity, Owner>;
};
template <class T, std::size_t Capacity, class Owner>
    requires takes_stream_ring<T, Capacity>
struct WireRingOf<T, Capacity, Owner> {
    using type = StreamRing<T, Capacity, Owner>;
};

}  // namespace detail

template <RingValue T, std::size_t Capacity, class Owner>
using WireRing = typename detail::WireRingOf<T, Capacity, Owner>::type;

}  // namespace fixy::concurrent
