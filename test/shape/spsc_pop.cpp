// The probes of the empty pop of the two rings of a wire, of the full push of the SPSC ring,
// and of its deferred pop.
//
// test/shape/check_spsc_pop.py compiles this unit with its own command of
// the compile database, and it reads the loops of the probes below.
// wait_for_item spins on try_pop_proven until the ring gives an item, as a
// consumer that waits does.  Its empty pop reloads the head in line (the
// reloads of fixy/concurrent/SpscRing.h), so its loop stays in the hot part
// and holds no call.  wait_for_streamed_item is the same loop on a StreamRing.
// wait_for_room spins on try_push_proven until the ring
// has room.  Its full push reloads the tail in a cold call, so it is the
// control: the check must see that call.  take_item_with_lines_ahead is one deferred pop that
// asks for the lines ahead, and take_item_past_the_limit is its control with no request.
//
// Each probe takes the ring and the position of its side by reference, so the
// optimizer cannot fold their loads into the code.  Each probe is [[gnu::used]]
// and [[gnu::noinline]], so the compiler emits it, and it is static, so its name
// stays in this unit.

#include <fixy/concurrent/SpscRing.h>
#include <fixy/concurrent/StreamRing.h>

#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>

#include <cstdint>

namespace crucible::shape {

// The one maker of the proofs of the ring of the probes.
struct SpinOwner final {
    [[nodiscard]] static constexpr ::fixy::SoleWriterProof<SpinOwner, ::fixy::concurrent::SpscProducerRole>
    producer() noexcept {
        return {};
    }
    [[nodiscard]] static constexpr ::fixy::SoleWriterProof<SpinOwner, ::fixy::concurrent::SpscConsumerRole>
    consumer() noexcept {
        return {};
    }
};

using SpinRing = ::fixy::concurrent::SpscRing<std::uint64_t, 64, SpinOwner>;
using SpinStream = ::fixy::concurrent::StreamRing<std::uint64_t, 1024, SpinOwner>;
using DeepRing = ::fixy::concurrent::SpscRing<std::uint64_t, 4096, SpinOwner>;

// A consumer that waits for an item: each empty pop runs the reload of the
// head, and the loop goes on after a spin hint.
[[gnu::used, gnu::noinline]] static std::uint64_t wait_for_item(SpinRing& ring,
                                                                SpinRing::ConsumerPosition& own) noexcept {
    for (;;) {
        std::uint64_t found = 0;
        bool const is_found = ring.try_pop_proven(SpinOwner::consumer(), own)
                                  .match(
                                      [&found](std::uint64_t item) noexcept {
                                          found = item;
                                          return true;
                                      },
                                      []() noexcept { return false; });
        if (is_found) return found;
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The same consumer on the ring over lines of items.  Its empty pop looks at the count of
// the line in line (the empty edge of fixy/concurrent/StreamRing.h).
[[gnu::used, gnu::noinline]] static std::uint64_t wait_for_streamed_item(SpinStream& ring,
                                                                         SpinStream::ConsumerPosition& own) noexcept {
    for (;;) {
        std::uint64_t found = 0;
        bool const is_found = ring.try_pop_proven(SpinOwner::consumer(), own)
                                  .match(
                                      [&found](std::uint64_t item) noexcept {
                                          found = item;
                                          return true;
                                      },
                                      []() noexcept { return false; });
        if (is_found) return found;
        CRUCIBLE_SPIN_PAUSE;
    }
}

// A producer that waits for room: each full push runs the cold reload of the
// tail, and the loop goes on after a spin hint.
[[gnu::used, gnu::noinline]] static void wait_for_room(SpinRing& ring, SpinRing::ProducerPosition& own,
                                                       std::uint64_t item) noexcept {
    while (!ring.try_push_proven(SpinOwner::producer(), own, item)) {
        CRUCIBLE_SPIN_PAUSE;
    }
}

// One pop of the deferred tail by request.  The pop that publishes the tail asks for the cells
// of one interval ahead (the lines ahead of fixy/concurrent/SpscRing.h).  An interval of 64
// items has eight lines.  One of 256 items has more lines than the limit, so its pop asks for
// nothing.
template <std::size_t Interval>
[[nodiscard, gnu::always_inline]] inline std::uint64_t take_deferred(DeepRing& ring,
                                                                     DeepRing::DeferredPosition& own) noexcept {
    using ::fixy::concurrent::LinesAhead;
    using ::fixy::concurrent::StreamRest;
    return ring.try_pop_deferred_proven<Interval, StreamRest::never, LinesAhead::by_request>(SpinOwner::consumer(), own)
        .value_or(0);
}
[[gnu::used, gnu::noinline]] static std::uint64_t take_item_with_lines_ahead(DeepRing& ring,
                                                                             DeepRing::DeferredPosition& own) noexcept {
    return take_deferred<64>(ring, own);
}
[[gnu::used, gnu::noinline]] static std::uint64_t take_item_past_the_limit(DeepRing& ring,
                                                                           DeepRing::DeferredPosition& own) noexcept {
    return take_deferred<256>(ring, own);
}

}  // namespace crucible::shape
