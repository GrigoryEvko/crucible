#pragma once

// The names of an execution of the model checker, and what a thread knows of it.
//
//   ThreadIndex, LocationIndex, MessageIndex
//              a thread, an atomic cell, and a store of a cell
//   Order      the order of an operation
//   Knowledge  the last message of each cell and the count of the operations of
//              each thread that happen before

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model {

// The bounds of one execution: the threads, the locations of atomic operations,
// the stores of one location, and the stores of all locations.  The thread 0
// runs the body of the test.
inline constexpr std::size_t kThreads = 5;
inline constexpr std::size_t kLocations = 64;
inline constexpr std::size_t kPlaces = 48;
inline constexpr std::size_t kMessages = 1024;

using ThreadIndex = ::fixy::Index<kThreads>;
using LocationIndex = ::fixy::Index<kLocations>;
using MessageIndex = ::fixy::Index<kMessages>;

enum class Order : std::uint8_t {
    relaxed,
    acquire,
    release,
    acq_rel,
    seq_cst,
};

[[nodiscard]] constexpr bool acquires(Order order) noexcept {
    return order == Order::acquire || order == Order::acq_rel || order == Order::seq_cst;
}
[[nodiscard]] constexpr bool releases(Order order) noexcept {
    return order == Order::release || order == Order::acq_rel || order == Order::seq_cst;
}

// Puts entry at the end of list, whose capacity holds each entry that can come.
template <class Entry, std::size_t Count>
void keep(::fixy::FixedList<Entry, Count>& list, Entry const& entry) noexcept {
    static_cast<void>(list.append(entry).expect("a list of the model checker has room for each entry"));
}

// The count of the operations of each thread that happen before.
struct Clock final {
    ::fixy::FixedArray<std::uint32_t, kThreads> counts{};

    void join(Clock const& other) noexcept {
        for (ThreadIndex const thread : counts.indices())
            counts.set(thread, ::fixy::max(counts.at(thread), other.counts.at(thread)));
    }
};

// The newest message of each location that a thread, a fence or a message knows.
// A number below the first message of the location, such as the zero of an empty
// view, stands for that first message.
struct View final {
    ::fixy::FixedArray<std::uint16_t, kLocations> newest{};
};

struct Knowledge final {
    View view{};
    Clock clock{};
};

// The place of each message in the modification order of its location.
using Positions = ::fixy::FixedArray<std::uint32_t, kMessages>;

}  // namespace crucible::test::model
