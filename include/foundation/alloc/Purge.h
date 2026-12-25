#pragma once

// The vocabulary of the purge of a chunk source (the purge of
// foundation/alloc/Window.h).
//
//   PurgeCensus              the counts of one step of a purge
//   add_census(total, more)  the sum of two censuses
//   PurgeStep                the census of one step and its progress: the
//                            flip of the epoch, or the rest carried to the
//                            next step
//   ChunkPurgeWriter<Owner>  the proof of the one purger of a source that
//                            Owner holds
//   SpanPurgeWriter<Owner>   the same proof for a span source
//   HostChunkPurgeDoor       the door of the one purger of the host
//   HostChunkPurge::step_()  one step of the purge of the host: the free spans
//                            and the older dirty generation of the host
//                            source, which only the door reaches (the purge of
//                            the host of foundation/alloc/Root.h)
//
// The header reads no type of the heap, so a purger includes it with no
// header of the window or of the root.  This header is in the layer
// F0_primitives of utils/rule-table.txt, and src/foundation/alloc/Root.cpp
// holds the body of HostChunkPurge::step_.

#include <foundation/NoObject.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/core/Quantity.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The counts of one step of a purge (the purge): the chunks that went
// purged, the decommits that gave their pages back, the decommits that the
// kernel refused with the chunks that they kept dirty, and the chunks that
// the back-off of an earlier refusal kept dirty with no call.
struct PurgeCensus final {
    ::foundation::core::ElementCount purged_chunks{std::size_t{0}};
    ::foundation::core::ElementCount runs{std::size_t{0}};
    ::foundation::core::ElementCount refused_runs{std::size_t{0}};
    ::foundation::core::ElementCount refused_chunks{std::size_t{0}};
    ::foundation::core::ElementCount deferred_chunks{std::size_t{0}};
    // The free spans with no page left, and the ones whose decommit the kernel
    // refused (the purge of foundation/alloc/Spans.h).
    ::foundation::core::ElementCount purged_spans{std::size_t{0}};
    ::foundation::core::ElementCount refused_spans{std::size_t{0}};
};

// The sum of two censuses, such as of the steps of one generation.  The
// counts of a window stay far below the range of a count, so no sum wraps.
[[nodiscard]] constexpr PurgeCensus add_census(PurgeCensus total, PurgeCensus more) noexcept {
    return PurgeCensus{
        .purged_chunks = ::foundation::core::ElementCount{total.purged_chunks.raw() + more.purged_chunks.raw()},
        .runs = ::foundation::core::ElementCount{total.runs.raw() + more.runs.raw()},
        .refused_runs = ::foundation::core::ElementCount{total.refused_runs.raw() + more.refused_runs.raw()},
        .refused_chunks = ::foundation::core::ElementCount{total.refused_chunks.raw() + more.refused_chunks.raw()},
        .deferred_chunks = ::foundation::core::ElementCount{total.deferred_chunks.raw() + more.deferred_chunks.raw()},
        .purged_spans = ::foundation::core::ElementCount{total.purged_spans.raw() + more.purged_spans.raw()},
        .refused_spans = ::foundation::core::ElementCount{total.refused_spans.raw() + more.refused_spans.raw()},
    };
}

// The progress of one step of a purge (the purge).
enum class PurgeProgress : std::uint8_t {
    // The older generation of each node was empty at the end of the step, so
    // the step flipped the epoch.
    flipped,
    // The step spent its bound of runs, and the older generation keeps the
    // rest for the next step.  The epoch did not flip.
    carried,
};

// The census of one step of a purge and its progress (the purge).
struct PurgeStep final {
    PurgeCensus census{};
    PurgeProgress progress{PurgeProgress::carried};
};

// The role of the one purger of a chunk source (the purge).
struct ChunkSourcePurge final {};

// The proof of the one purger of a chunk source that Owner holds (the
// purge).  Only Owner makes one, and its own types keep one purger of the
// source: the purger of the host source of fixy/os/ChunkPurger.h holds the
// singleton claim of its tag, and a test makes it for a source of its own.
// A proof does not copy or move, so no holder keeps it past the call that
// the owner made it for (foundation/SoleWriterProof.h).
template <class Owner>
using ChunkPurgeWriter = ::foundation::SoleWriterProof<Owner, ChunkSourcePurge>;

// The role of the one purger of a span source, and its proof, by the same rule
// (the purge of foundation/alloc/Spans.h).
struct SpanSourcePurge final {};
template <class Owner>
using SpanPurgeWriter = ::foundation::SoleWriterProof<Owner, SpanSourcePurge>;

// The door of the one purger of the host to the purge of the host source
// (the purge of the host of foundation/alloc/Root.h).  HostChunkPurge
// befriends it.  Its one definition is in fixy/os/ChunkPurger.h, which the
// home row of utils/rule-table.txt names, and it reaches the purge only for
// the purger of that header, which holds the singleton claim of the purger of
// the process.
class HostChunkPurgeDoor;

namespace detail {

// The testing door of the root (foundation/heap/RootTesting.h).  It takes a
// step only in a process with no ready root, where a step purges nothing, so
// it is no second purger of the host.
class RootTestingDoor;

}  // namespace detail

// The purge of the host source of the root (the purge of the host).  Its one
// member is private.  Of its two friends, only HostChunkPurgeDoor reaches a
// step that purges, so no other code purges the host source: the root gives
// the source out to no caller.  No object of the class exists.
class HostChunkPurge final : ::foundation::NoObject<HostChunkPurge> {
    friend class HostChunkPurgeDoor;
    friend class detail::RootTestingDoor;

    // One step of the purge of the free spans of the process (purge_older of
    // foundation/alloc/Spans.h).  When they have nothing more for this period, the
    // same call takes one step of the purge of the older dirty generation of the
    // host source (purge_step of foundation/alloc/Window.h).  The two sources flip
    // together.  This class makes the proof of their one purger.  In a process
    // whose root is not ready, the step makes no root: it finds no chunk and no
    // span, and its progress is flipped (src/foundation/alloc/Root.cpp).
    // Complexity: one step of each purge, so at most kSpanPurgeBytesPerStep bytes
    // of spans, and kPurgeRunsPerStep madvise calls for the chunks.
    [[nodiscard]] static PurgeStep step_() noexcept;
};

}  // namespace foundation::alloc
