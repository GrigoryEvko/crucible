// The probes of the body of a visit in place of fixy/concurrent/StreamRing.h.
//
// test/shape/check_visit_bodies.py compiles this unit with its own command of the compile
// database, and it counts the calls of read_items in each probe.  The body of each visit is
// one such call, so the count tells how often the code of the visit holds its body.
//
// visit_taken_wide and visit_taken_counted visit a ring whose consumer takes the lines that it
// read.  visit_left_wide and visit_left_counted visit a ring of the same items that takes none,
// so they are the measure.  A take that stands in an arm of its own with a second body adds a
// call to the first two.
//
// Each probe takes the ring and the position by reference, so the optimizer cannot fold their
// loads into the code.  Each probe is [[gnu::used]] and [[gnu::noinline]], so the compiler emits
// it, and it is static, so its name stays in this unit.

#include <fixy/Core.h>
#include <fixy/concurrent/StreamRing.h>

#include <foundation/SoleWriterProof.h>

#include <cstddef>
#include <cstdint>

namespace crucible::shape {

// The one maker of the proofs of the rings of the probes.
struct VisitOwner final {
    [[nodiscard]] static constexpr ::fixy::SoleWriterProof<VisitOwner, ::fixy::concurrent::SpscConsumerRole>
    consumer() noexcept {
        return {};
    }
};

// An item of 24 bytes.  Eight of them fill three cache lines, and one count serves all lines.
struct WideItem final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
};

using TakenWide = ::fixy::concurrent::StreamRing<WideItem, 4096, VisitOwner>;
using LeftWide = ::fixy::concurrent::StreamRing<WideItem, 1024, VisitOwner>;
using TakenCounted = ::fixy::concurrent::StreamRing<std::uint64_t, 4096, VisitOwner>;
using LeftCounted = ::fixy::concurrent::StreamRing<std::uint64_t, 1024, VisitOwner>;
static_assert(TakenWide::is_visited_line_taken && !LeftWide::is_visited_line_taken);
static_assert(TakenCounted::is_visited_line_taken && !LeftCounted::is_visited_line_taken);

// The body of each visit.  noipa keeps it out of its caller, so each copy of the body is a call.
template <class T>
[[gnu::noipa]] static void read_items(::fixy::View<T const> /*items*/) noexcept {}

template <class Ring>
[[nodiscard, gnu::always_inline]] inline std::size_t visit_once(Ring& ring,
                                                                typename Ring::ConsumerPosition& own) noexcept {
    using Item = typename Ring::value_type;
    return ring.try_visit_proven(VisitOwner::consumer(), own,
                                 [](::fixy::View<Item const> items) noexcept { read_items(items); });
}

[[gnu::used, gnu::noinline]] static std::size_t visit_taken_wide(TakenWide& ring,
                                                                 TakenWide::ConsumerPosition& own) noexcept {
    return visit_once(ring, own);
}
[[gnu::used, gnu::noinline]] static std::size_t visit_left_wide(LeftWide& ring,
                                                                LeftWide::ConsumerPosition& own) noexcept {
    return visit_once(ring, own);
}
[[gnu::used, gnu::noinline]] static std::size_t visit_taken_counted(TakenCounted& ring,
                                                                    TakenCounted::ConsumerPosition& own) noexcept {
    return visit_once(ring, own);
}
[[gnu::used, gnu::noinline]] static std::size_t visit_left_counted(LeftCounted& ring,
                                                                   LeftCounted::ConsumerPosition& own) noexcept {
    return visit_once(ring, own);
}

}  // namespace crucible::shape
