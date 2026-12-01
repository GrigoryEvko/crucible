#pragma once

// The typed words of the table of leases of the foreground
// (crucible/HeldRegions.h): the origin of a lease and the words of one read
// of the cells.  Each names the word of a region in the region store,
// BackgroundThread::RegionWord, so this header includes the header of the
// pipeline, and crucible/HeldRegions.h does not (the word of the region store
// there).  A caller that gives an origin or reads the cells includes this
// header.

#include <crucible/BackgroundThread.h>
#include <crucible/HeldRegions.h>
#include <fixy/Core.h>

#include <cstdint>

namespace crucible {

// The word of one cell of HeldRegions: the store word of a lease, or the word
// zero.  The word zero has the generation zero, which no key has, so it names
// no slot of the store.
struct HeldRegionWord {
    BackgroundThread::RegionWord word{0};
};

// Where the region of a lease lives: in the region store of the pipeline,
// under its word, or in the arena of a load, in its slot.  Only the table reads
// it, at the insert of a lease.
class HeldRegions::Origin final {
public:
    constexpr explicit Origin(BackgroundThread::RegionWord word) noexcept : place_{word} {}
    constexpr explicit Origin(LoadSlot slot) noexcept : place_{slot} {}

private:
    friend class HeldRegions;

    ::fixy::OneOf<BackgroundThread::RegionWord, LoadSlot> place_;
};

// The words of one write of the cells, with the tag of the region store: the
// first count cells hold the store words of the leases, and generation counts
// the writes up to this one.
struct HeldRegions::Read {
    ::fixy::FixedArray<HeldRegionWord, CAP> words{};
    uint64_t count = 0;
    uint64_t generation = 0;
};

// The read of the cells of a table, with the tag of the region store.  It is a
// class of its own, because an Option names a complete Read only after the
// class of Read.
struct HeldRegions::CellReader final {
    // The words of the last write of the cells of held, or none while a write
    // stands open.  Each thread can read.  It waits for nothing.  The words
    // leave the table here with the tag of the region store.  The body is in
    // src/HeldRegions.cpp.  Complexity: O(CAP).
    [[nodiscard]] static ::fixy::Option<Read> try_read(HeldRegions const& held) noexcept;
};

}  // namespace crucible
