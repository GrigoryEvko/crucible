#pragma once

// The vocabulary of the purge of a chunk source (the purge of
// foundation/alloc/Window.h).
//
//   PurgeCensus              the counts of one purge of one generation
//   ChunkPurgeWriter<Owner>  the proof of the one purger of a source that
//                            Owner holds
//   HostChunkPurgeDoor       the owner of the proof of the one purger of the
//                            host source of the root
//   purge_host_chunks(writer)
//                            purges the older dirty generation of the host
//                            source, for the one purger of the host (the
//                            purge of the host of foundation/alloc/Root.h)
//
// The header reads no type of the heap, so a purger includes it with no
// header of the window or of the root.  This header is in the layer
// F0_primitives of utils/rule-table.txt, and src/foundation/alloc/Root.cpp
// holds the body of purge_host_chunks.

#include <foundation/SoleWriterProof.h>
#include <foundation/core/Quantity.h>

#include <cstddef>

namespace foundation::alloc {

// The counts of one generation of a purge (the purge): the chunks that went
// purged, the decommits that gave their pages back, and the decommits that
// the kernel refused with the chunks that they kept dirty.
struct PurgeCensus final {
    ::foundation::core::ElementCount purged_chunks{std::size_t{0}};
    ::foundation::core::ElementCount runs{std::size_t{0}};
    ::foundation::core::ElementCount refused_runs{std::size_t{0}};
    ::foundation::core::ElementCount refused_chunks{std::size_t{0}};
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

// The owner of the proof of the one purger of the host source (the purge of
// the host of foundation/alloc/Root.h).  Its one definition is in
// fixy/os/ChunkPurger.h, which the home row of utils/rule-table.txt names.
// It makes the proof only for the purger of that header, which holds the
// singleton claim of the purger of the process.
class HostChunkPurgeDoor;

// Purges the older dirty generation of the host source of the root, and then
// flips its epoch (the purge of foundation/alloc/Window.h).  The writer
// proves the one purger of the host source, and only HostChunkPurgeDoor
// makes it.  No other door purges the host source: the root gives the source
// out to no caller.  The call initializes the root at its first use.
// Complexity: the purge of one generation of the host source.
[[nodiscard]] PurgeCensus purge_host_chunks(ChunkPurgeWriter<HostChunkPurgeDoor> const& writer) noexcept;

}  // namespace foundation::alloc
