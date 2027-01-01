#pragma once

// The write of the lines of a run of bytes out of the caches.
//
//   LineEvictor evictor{}      reads which instruction the calling core has
//   evictor.evict(bytes)       each line of the bytes goes to the memory, and it leaves each cache
//
// Use
//   A thread fills a buffer, a second one reads it, and the first one fills it again.  When the
//   two run in different L3 groups, the caches of the reader keep the lines after its last read.
//   The next write of each line must then take it out of a cache of another group, and that
//   costs more than a line of the memory.  A write of 704 KiB takes 346 us then on an EPYC 9754,
//   and 28 us after the reader wrote the lines out.  The call takes 30 us there, on the thread
//   that has the time.
//
//   Two threads of one L3 group share the lines in it.  There the call makes the next write
//   slower, so the caller asks for the groups first (is_in_other_l3_group of
//   fixy/concurrent/ThreadPlaces.h).
//
// Values
//   The call changes no byte.  So it can run beside readers and writers of the same lines, and it
//   orders nothing between them.  A line that a thread touches after the call is in a cache again.
//
// Instructions
//   x86-64    CLFLUSHOPT, and CLFLUSH on a core without it, such as an Intel core before Skylake.
//             CLFLUSH waits for the flush before it, and it needs 37 us in the case of the use.  An
//             SFENCE after the last line waits for the flushes.  CLWB is no choice: it writes a line
//             to the memory and lets the caches keep it.  On Zen 4 the next write of the other
//             group then costs as much as with no call.
//   aarch64   DC CIVAC, with the least line of the caches from CTR_EL0, and a DSB after the last
//             line.  Linux lets a program run both.  A line goes to the point of coherency, which can
//             be a cache of the whole system.  No measure on such a host stands behind this arm.
//
// Life of an evictor
//   The constructor asks the core for its features, and a guest pays about 3 us for the two answers
//   of its hypervisor.  So the owner of a buffer makes one evictor and keeps it, and no flush asks
//   again.  The cores of one host have the same features, so the evictor is right on each of them.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  The door file is
// src/foundation/os/CacheLines.cpp.

#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

class LineEvictor final {
public:
    // Reads the features of the calling core.  Complexity: two reads of CPUID on x86-64, and one of a
    // register on aarch64.
    LineEvictor() noexcept;

    // Writes each line with a byte of the run to the memory, and takes it out of each cache of the
    // host.  A line at an end of the run can also hold bytes beside it, and they keep their values too.
    // Each page of the run can be read.  Complexity: one instruction for each line, and one fence.
    void evict(core::View<std::uint8_t const> bytes) const noexcept;

private:
    // The distance between two flushes: the bytes of the least line.
    std::size_t line_;
    // False for an x86-64 core that has CLFLUSH alone.
    bool is_unordered_;
};

}  // namespace foundation::os
