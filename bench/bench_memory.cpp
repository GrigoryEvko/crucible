// The bench of record of the memory symbols of the base: memcpy, memmove,
// memset and memcmp of src/foundation/os/Memory.cpp, against those of glibc.
//
// Doors
//   Each row calls its function through each of three doors:
//   - direct: the hidden symbol of the program, with no jump of a PLT, as
//     each caller of the base calls it.  The program links foundation_memory
//     as a whole archive, as each program of the tree does.
//   - ours: the symbol of the base in the shared library bench_memory_ours
//     (bench/memory_ours.cpp), through the PLT of the library.
//   - glibc: the symbol of glibc through the PLT of the shared library
//     bench_memory_glibc (bench/memory_glibc.cpp), which links no part of
//     the base.  Its call then goes through the PLT of glibc, as each call of
//     glibc from a program does, to the body that the IFUNC of glibc picks.
//   Each other library that links into a program of the tree, such as a
//   pinned reference of a bench, copies through the symbols of the base too.
//
// Rows
//   The functions are a copy, a move to a higher address and a move to a
//   lower address with an overlap of half the count, a fill, a compare of two
//   equal ranges, which reads each byte, and the equality of the same two
//   ranges.  The compare gives an order, as memcmp does.  The equality gives
//   no order: it is equal_run of foundation/core/MemoryRuns.h, and __memcmpeq
//   is the door of glibc beside it.  The counts are each edge of
//   a class of foundation/core/MemoryForms.h, the edge less 1 and plus 1, then
//   each power of two up to 64 MiB.  Each count runs at five pairs of offsets
//   from a line of 64 bytes, the target first: (0, 0), (1, 0), (0, 3),
//   (31, 17), and (3963, 3965), where each range of 6 bytes or more crosses
//   the end of the first page of its block.  Each block starts a page.  Each
//   row runs one call again and again, so the blocks of a
//   count that fits a cache stay in it.
//
//   A row holds five rounds, and each round measures each door one time.
//   The first door of a round moves by one at each round.  Each time is the
//   ns of one call, in the mean of a batch of calls.  A door of a row gives
//   the median of the p50 of its rounds, the median of their p99, the
//   largest time, and the spread: the largest p50 of a round less the
//   smallest.
//
// Reports
//   Each door of a row gives one report of the harness, with the name
//   "KIND SIZE B (TARGET,SOURCE) DOOR", such as "copy 513 B (1,0) glibc".  It
//   is the report of the middle round: the round whose p50 is the median of
//   the five.  So loop bench judges the steal and the pauses of the loop that
//   gave the number, and it runs the bench again until each report has its
//   clean copies.  A ratio of record compares the reports of two doors over
//   those runs.  The verdict below is the verdict of one run.
//
// Verdict
//   A count of at most 256 bytes compares ours with glibc, each through one
//   jump of a PLT, because one jump is a large part of a short call.  The jump
//   of ours leads to another page of code, which costs one cycle, and a caller
//   of the base pays no jump.  So a record gives the doors ours and direct for
//   such a count.  A larger count compares direct with glibc.  A row misses
//   when one of these holds:
//   - Its p50 is above the p50 of glibc by more than the larger spread.
//   - Its p99 is more than 10% above the p99 of glibc.
//   - It is a large row, and its rate is below 90% of the floor of its kind.
//   A large row has a count of at least two times the L3 of the host, so its
//   blocks stream from memory, as the streams of bench_host_calibrate do.
//   The floors come from the streams of one core in the host profile: the
//   copy stream for a copy and a move, the write stream for a fill, and the
//   read stream for a compare.  A rate counts the bytes that a call reads
//   and writes, as the streams do.  The bench prints the verdict of each
//   class of counts of each function, and each row that misses.
//
// Floor
//   Before the rows of each count, the bench reads the clock of the core
//   (bench::CoreClock::measure_now), and each door of a row also gives its
//   p50 in cycles of that clock.  With a profile that measured the ladders of
//   one core, each row prints its floor in ns and in cycles, the working set
//   of its point of the ladders, the clock, and the share of the floor in the
//   p50 of each door (the floor of a row, FloorFacts below).  A row whose
//   floor is above the p50 of a door prints a warning line, and the end gives
//   their count, because such a floor is wrong.  A floor above the p50 of a
//   door by more than the noise of the door, the larger of its spread and of
//   the step of its grid, makes the row miss (is_floor_beaten).  Each door
//   line gives that step: the least step of the TSC (bench::Timer) over the
//   calls of a sample, the least change of a p50.  `bench_memory check` tests
//   the arithmetic of the floor on fixed ladders, at each point of a ladder
//   and at two clocks, and prints each floor of the test.
//
// Distance of the blocks
//   The target block starts 72 MiB after the source block, in one range of
//   address space.  The bench prints the distance, because it can change a time
//   up to three times on Zen.
//
//   The first cache of Zen finds a line through its set and a hash of its
//   address.  A line of the source and a line of the target with the same set and
//   the same hash push each other out.  The hash joins two address bits in each
//   of eight pairs: 12 and 27, 13 and 26, 14 and 25, 15 and 20, 16 and 21, 17 and
//   22, 18 and 23, 19 and 24.  A copy of 1 KiB measures each pair on Zen 4c.  A
//   distance of 128 MiB changes bit 27, so each page has the hash of its
//   neighbor, and a copy is slow from 8 KiB on.  64 MiB changes bit 26, and a copy
//   is slow from 16 KiB on.  256 MiB changes no bit of the hash, and each copy
//   that fits the first cache is slow.
//
//   The number 72 has two reasons:
//   - The target block starts behind the whole source block, which holds the
//     largest count of 64 MiB and its rooms.
//   - The lowest set bit of 72 MiB is bit 23.  The lowest set bit of a distance
//     always changes, for each start of the blocks.  Only bit 18 can change the
//     hash back, so a line of the source and a line of the target with one hash lie
//     at least 256 KiB apart in their blocks.  A copy that fits the first cache has
//     no such two lines.
//   Another core can have another hash, and 72 MiB can be a slow distance there.
//   A reader of a record of such a core starts from the printed distance.
//
// Rows at a slow distance
//   A copy of 8 KiB at 128 MiB and a copy of 16 KiB at 64 MiB show how much each
//   door loses at a slow distance of Zen.  They run with the rows of the copy.
//   Each door of such a row gives one report, such as "slow distance copy 8192 B
//   +128 MiB glibc".  The rows have no verdict.
//
// Chains
//   A caller often reads an item right after a copy stored it, as a consumer of a
//   ring does.  A call of a row "chain copy 24 B" is one lap of 16 copies through
//   16 slots that stand side by side.  Each copy reads the slot that the copy
//   before it stored, so the row shows how long a reader waits for the stores.
//   The rows of the copy read bytes that no copy stored a moment before, and they
//   do not show it.
//   - fixed: copy_fixed of foundation/core/MemoryRuns.h with the count in its type.
//     No two of its stores overlap (CopyPiece of foundation/core/MemoryForms.h).
//   - direct and glibc: the calls of a count that only the run knows.  Both store
//     two registers that overlap at these counts, so each reader waits.
//   The rows run with the rows of the copy.  Each door of a row gives one report,
//   such as "chain copy 24 B fixed".  The rows have no verdict.
//
// Other rows of the compare and of the equality
//   Typed data starts at a multiple of 4, 8 or 16 bytes, so the distance of its two
//   ranges in a line is a multiple of 4.  The five pairs of offsets have no such
//   distance but 0.  The rows "typed compare 4096 B (8,0) glibc" have the offsets
//   (4, 0), (8, 0), (16, 0) and (32, 0) at some counts from 512 bytes to 64 KiB.
//
//   A compare of two equal ranges reads each byte.  The rows "compare to byte 512
//   of 4096 B (8,0) glibc" have one byte that differs at an eighth of the count,
//   at its half or at its last byte, so they show how fast a form finds it.  Their
//   rate counts the bytes up to that byte.
//
//   The equality has the same rows, such as "typed equal 4096 B (8,0) glibc" and
//   "equal to byte 512 of 4096 B (8,0) glibc".  A form that is fast for two equal
//   ranges can be slow for two that differ early, and only these rows show it.
//   Both kinds of rows run with the rows of their function, and they have no
//   verdict.
//
// Check
//   Before the rows, each door of each function runs one time at each count
//   up to 1 MiB and each pair of offsets.  The bench compares the bytes of
//   the window of the call with the bytes of the definition of the function,
//   and it ends the process at the first byte that differs.
//   `bench_memory check` runs only the check, up to 64 KiB, as the test
//   bench_memory_check does.
//
// Page copies
//   A copy of 4, 16 and 64 KiB whose target lies 0, 256 and 2048 bytes past its
//   source in the page.  A distance of 0 is a copy from page to page.
//   - warm: one target again and again, so a cache holds it.
//   - cold: the target walks page after page through 64 MiB, so a core with less
//     than 32 MiB of cache holds no line of it.  The source walks through 64 KiB
//     at the same time, so each copy keeps its distance.
//   - small: blocks with the pages that the kernel gives with no advice, which
//     are pages of 4 KiB when the THP mode of the host is madvise or never.
//   - huge: blocks with the advice for pages of 2 MiB.
//   The doors are direct, glibc and loop, a plain loop of loads and stores of 64
//   bytes that runs up.  Each door of a cold row first writes 32 MiB with no
//   clock, so its times pay for its own dirty lines and not for those of the
//   door before it.  Each door of a row gives one report, such as "page copy
//   4096 B +0 cold small glibc".  The rows have no verdict.
//
//   A core compares the low bits of the physical address of a load with those of
//   its older stores, 16 bits on Zen 4c.  With a match, a copy up waits for a
//   store that it does not need.  In a huge page the low 21 bits of the program
//   are those of the physical address, so each copy of a row "+256 warm huge"
//   has the match, and such a row shows its full cost for a door that runs up.
//   In small pages the kernel picks the physical bits 12 to 15, so a row "+256
//   warm small" has the match in one of 16 runs for each page.
//
// Selection
//   `bench_memory KIND` runs the check and the rows of one kind: copy,
//   move-up, move-down, fill, compare or equal.  `bench_memory page-copy` runs
//   the page copies, and `bench_memory chain` runs the chains alone.  With no
//   argument, the bench runs the rows of each kind and the page copies.
//
// Level of glibc
//   The IFUNC of glibc picks the bodies of the highest level of the host, not
//   of the build.  So on a host with AVX-512 the rows of a build at x86-64-v3
//   compare AVX2 with AVX-512, and they show what such a build loses there.
//   The record of the level v3 itself masks AVX-512 for glibc with this
//   variable, as one word:
//     GLIBC_TUNABLES=glibc.cpu.hwcaps=-AVX512F,-AVX512VL,-AVX512BW
//   sudo and the launcher of the capabilities run in secure mode, where glibc
//   drops the variable with no message.  So a variable of the shell gives the
//   AVX-512 bodies again, and no line of the output tells it.
//
//   Thus a script behind the launcher sets the variable.  The record takes a
//   second build directory with the CMakeCache.txt and the .cmake of the build,
//   and with this script as its bench/bench_memory:
//     #!/bin/sh
//     /usr/bin/env VARIABLE PROBE
//     exec /usr/bin/env VARIABLE BUILD/bench/bench_memory "$@"
//   CRUCIBLE_BENCH_BUILD names that directory, and `loop bench --no-build
//   --rounds 5 bench_memory` runs it.  So one claim holds all rounds, loop
//   bench judges them, and each round proves the bodies.  The run of a command
//   (--command) claims a core for each round, and the steal of one round can
//   put that core out of the next claim.
//
//   PROBE prints the body of a function that glibc picks, such as this one:
//     /usr/bin/python3 -c 'import ctypes as c; print(hex(
//       c.cast(c.CDLL("libc.so.6").memcpy, c.c_void_p).value
//       - min(int(l.split("-")[0], 16) for l in open("/proc/self/maps")
//             if "libc.so.6" in l)))'
//   It prints the offset of the body in libc.so.6, and objdump -d with
//   --start-address names it: __memcpy_avx_unaligned_erms with the mask, and
//   __memcpy_avx512_unaligned_erms without it, in glibc 2.43.
//
// Other benches
//   A core shares its cache of level 3 and its way to the memory with each
//   other core of its L3 group, and loop bench lets a different bench run
//   there.  A row of 1 MiB and more then takes longer.  The copy of 64 KiB
//   keeps its time.  These counts of the copy of 16 MiB of glibc come from the
//   records of 351 runs on the bench VM, and not from an experiment:
//     no other bench                   45 runs, median  836 us, p90  851 us
//     a bench only in another group    10 runs, median 1015 us, p90 1142 us
//     a bench in the same group       296 runs, median 1323 us, p90 3058 us
//   The three doors of one run move together.  So the ratio to glibc in one
//   run is a result at each count.  The time of a row of 1 MiB and more is one
//   only when no other bench ran in the group.
//
// Two states of the compare
//   A compare of 1 to 4 MiB whose two offsets differ has two times, about 10%
//   apart: 75 or 83 us at 2 MiB.  Each door goes from one to the other between
//   two loops of one run, also the door of glibc.  The cause is not known.  So
//   a ratio of one such row shows no difference below 12% (rows with two
//   states of utils/assay/loop/bench_compare.py).
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/os/Args.h>
#include <fixy/os/HostProfile.h>
#include <foundation/Quarantine.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;

// The functions of a row.
enum class Kind : std::uint8_t {
    Copy,
    MoveUp,
    MoveDown,
    Fill,
    Compare,
    Equal,
};
inline constexpr std::size_t kKindCount = 6;
inline constexpr ::fixy::FixedArray<Kind, kKindCount> kKinds{Kind::Copy, Kind::MoveUp,  Kind::MoveDown,
                                                             Kind::Fill, Kind::Compare, Kind::Equal};

// The doors of a row (the doors of the head comment).
enum class Door : std::uint8_t {
    Direct,
    Ours,
    Glibc,
};
inline constexpr std::size_t kDoorCount = 3;
inline constexpr ::fixy::FixedArray<Door, kDoorCount> kDoors{Door::Direct, Door::Ours, Door::Glibc};

inline constexpr std::size_t kRounds = 5;
inline constexpr std::size_t kLineBytes = 64;
// The bytes before the first byte and after the last byte of each row in a
// block.  They hold the offsets of the pairs and the guard bytes of the check.
inline constexpr std::size_t kRoomBytes = 2 * kLineBytes;
// The bytes on each side of the window of a call that the check reads.
inline constexpr std::size_t kGuardBytes = 32;
// The largest count that the verdict judges through the PLT of each door.
inline constexpr std::size_t kPltEdge = 256;
// The largest count of the check before the rows, and of the check alone,
// which covers each class of the forms in less time under a sanitizer.
inline constexpr std::size_t kCheckLargest = std::size_t{1} << 20;
inline constexpr std::size_t kTestLargest = std::size_t{64} << 10;
inline constexpr std::size_t kLargest = std::size_t{64} << 20;
inline constexpr std::uint8_t kFillByte = 0x5A;
inline constexpr std::size_t kRowWallMs = 2000;
inline constexpr double kP99Margin = 1.10;
inline constexpr double kFloorShare = 0.90;
// The shift of the positions of the pattern of the target block, so the
// target block holds other bytes than the source block at each offset.
inline constexpr std::size_t kTargetSalt = 0x9E37;

inline constexpr std::size_t kSizeCount = 41;
inline constexpr ::fixy::FixedArray<std::size_t, kSizeCount> kSizes{
    1,
    2,
    3,
    4,
    7,
    8,
    15,
    16,
    17,
    31,
    32,
    33,
    63,
    64,
    65,
    127,
    128,
    129,
    255,
    256,
    257,
    511,
    512,
    513,
    std::size_t{1} << 10,
    std::size_t{2} << 10,
    std::size_t{4} << 10,
    std::size_t{8} << 10,
    std::size_t{16} << 10,
    std::size_t{32} << 10,
    std::size_t{64} << 10,
    std::size_t{128} << 10,
    std::size_t{256} << 10,
    std::size_t{512} << 10,
    std::size_t{1} << 20,
    std::size_t{2} << 20,
    std::size_t{4} << 20,
    std::size_t{8} << 20,
    std::size_t{16} << 20,
    std::size_t{32} << 20,
    kLargest,
};

// The offsets of the target and of the source of a row from a line.  The rows of
// 4096 bytes at (1,0) and at (31,17) have a target that ends 129 and 159 bytes
// past a page.  So they show whether an end of a copy or of a fill stores a chunk
// across a page, which costs some 15 to 20 ns on Zen 4c (copy_up_ of
// foundation/core/MemoryForms.h).
struct OffsetPair {
    std::size_t target = 0;
    std::size_t source = 0;
};
inline constexpr std::size_t kPairCount = 5;
inline constexpr ::fixy::FixedArray<OffsetPair, kPairCount> kPairs{OffsetPair{0, 0}, OffsetPair{1, 0}, OffsetPair{0, 3},
                                                                   OffsetPair{31, 17}, OffsetPair{3963, 3965}};
// The room of the largest offset of a pair, after the room of each block.
inline constexpr std::size_t kPairRoomBytes = 4096;

// The classes of counts of the verdict: the last count of each class.
inline constexpr std::size_t kClassCount = 8;
inline constexpr ::fixy::FixedArray<std::size_t, kClassCount> kClassEnds{
    16, 32, 64, 128, kPltEdge, 512, std::size_t{1} << 20, kLargest};
inline constexpr ::fixy::FixedArray<::fixy::TextView, kClassCount> kClassNames{
    ::fixy::TextView{"1 to 16 B"},      ::fixy::TextView{"17 to 32 B"},   ::fixy::TextView{"33 to 64 B"},
    ::fixy::TextView{"65 to 128 B"},    ::fixy::TextView{"129 to 256 B"}, ::fixy::TextView{"257 to 512 B"},
    ::fixy::TextView{"513 B to 1 MiB"}, ::fixy::TextView{"2 to 64 MiB"}};

using RoundIndex = ::fixy::Index<kRounds>;
using DoorIndex = ::fixy::Index<kDoorCount>;
using TallyIndex = ::fixy::Index<kKindCount * kClassCount>;

[[nodiscard]] RoundIndex round_at(std::size_t raw) noexcept {
    return RoundIndex::check(raw).expect("a round lies below kRounds");
}

[[nodiscard]] DoorIndex door_at(std::size_t raw) noexcept {
    return DoorIndex::check(raw).expect("a door lies below kDoorCount");
}

[[nodiscard]] constexpr bool is_move(Kind kind) noexcept { return kind == Kind::MoveUp || kind == Kind::MoveDown; }

// True for a function that reads two ranges and writes no byte.
[[nodiscard]] constexpr bool is_read_only(Kind kind) noexcept { return kind == Kind::Compare || kind == Kind::Equal; }

[[nodiscard]] constexpr ::fixy::TextView name_of(Kind kind) noexcept {
    if (kind == Kind::Copy) return ::fixy::TextView{"copy"};
    if (kind == Kind::MoveUp) return ::fixy::TextView{"move up"};
    if (kind == Kind::MoveDown) return ::fixy::TextView{"move down"};
    if (kind == Kind::Fill) return ::fixy::TextView{"fill"};
    if (kind == Kind::Compare) return ::fixy::TextView{"compare"};
    return ::fixy::TextView{"equal"};
}

[[nodiscard]] constexpr ::fixy::TextView name_of(Door door) noexcept {
    if (door == Door::Direct) return ::fixy::TextView{"direct"};
    if (door == Door::Ours) return ::fixy::TextView{"ours"};
    return ::fixy::TextView{"glibc"};
}

// The place of one row in the blocks: the offset of the target in the target
// block, the offset of the source, and the count.  The source of a copy and
// of a compare is in the source block, and the source of a move is in the
// target block.
struct Spot {
    std::size_t target = 0;
    std::size_t source = 0;
    std::size_t size = 0;
};

[[nodiscard]] constexpr Spot spot_of(Kind kind, std::size_t size, OffsetPair pair) noexcept {
    std::size_t const shift = ::fixy::max(size / 2, std::size_t{1});
    std::size_t const target = kRoomBytes + pair.target;
    std::size_t const source = kRoomBytes + pair.source;
    if (kind == Kind::MoveUp) return Spot{target + shift, source, size};
    if (kind == Kind::MoveDown) return Spot{target, source + shift, size};
    return Spot{target, source, size};
}

// The source byte at a position.  The four shifts mix the bits of the
// position up to bit 26, so a move by any count of the rows finds other bytes
// at most positions of its window.
[[nodiscard]] constexpr std::uint8_t pattern_at(std::size_t position) noexcept {
    std::size_t const mixed = position ^ (position >> 7) ^ (position >> 13) ^ (position >> 19);
    return ::fixy::wrapping_narrow<std::uint8_t>(((mixed & 0xFFU) * 167U) + 59U);
}

[[nodiscard]] constexpr std::uint8_t target_pattern_at(std::size_t position) noexcept {
    return pattern_at(position + kTargetSalt);
}

void write_byte(::fixy::View<std::uint8_t> block, std::size_t position, std::uint8_t value) noexcept {
    *block.get(position).expect("the position is in the block") = value;
}

[[nodiscard]] std::uint8_t byte_at(::fixy::View<std::uint8_t> block, std::size_t position) noexcept {
    return *block.get(position).expect("the position is in the block");
}

// The pages of the two blocks of a row.
enum class PageSize : std::uint8_t {
    Small,
    Huge,
};
inline constexpr std::size_t kPageSizeCount = 2;
inline constexpr ::fixy::FixedArray<PageSize, kPageSizeCount> kPageSizes{PageSize::Small, PageSize::Huge};

// The start of the target block after the start of the source block (the
// distance of the blocks in the head comment).
inline constexpr std::size_t kBlockDistance = std::size_t{72} << 20;
// The unit of the bytes of a block: a whole count of pages on each host.
inline constexpr std::size_t kBlockUnitBytes = std::size_t{64} << 10;

// The two blocks of the rows in one range of address space, so their distance
// is the same in each run.  Each block starts a page, so each row also has the
// same offset in its page in each run.
class Blocks final {
public:
    // The blocks with at least the bytes of each one, the source with its
    // pattern and the target with zeros.  Huge pages take the advice for them
    // before the first write.  Complexity: linear in the bytes.
    [[nodiscard]] static Blocks reserve(std::size_t source_bytes, std::size_t target_bytes, PageSize pages) noexcept {
        std::size_t const source_held = whole_units_of(source_bytes);
        std::size_t const target_held = whole_units_of(target_bytes);
        CRUCIBLE_PRE(source_held <= kBlockDistance);
        ::foundation::os::Reservation reservation =
            ::foundation::os::reserve(::foundation::core::ByteCount{kBlockDistance + target_held},
                                      ::foundation::os::ReserveAlignment::huge_page)
                .expect("the host gives a reservation of the blocks");
        if (pages == PageSize::Huge) {
            bench::do_not_optimize(
                reservation.advise_huge(reservation.whole(), ::foundation::os::Placement::unknown()));
        }
        ::foundation::os::CommittedRange const source = commit_part(reservation, 0, source_held);
        ::foundation::os::CommittedRange const target = commit_part(reservation, kBlockDistance, target_held);
        std::size_t position = 0;
        for (std::uint8_t& byte : reservation.bytes_of(source)) {
            byte = pattern_at(position);
            ++position;
        }
        ::foundation::core::fill(reservation.bytes_of(target), std::uint8_t{0});
        return Blocks{std::move(reservation), source, target};
    }

    [[nodiscard]] ::fixy::View<std::uint8_t> source() & noexcept { return reservation_.bytes_of(source_); }
    [[nodiscard]] ::fixy::View<std::uint8_t> target() & noexcept { return reservation_.bytes_of(target_); }

    // The bytes from the first byte of the source block to the first byte of
    // the target block, from their addresses.
    [[nodiscard]] std::size_t distance() const noexcept {
        return reservation_.address_of(target_.reserved()) - reservation_.address_of(source_.reserved());
    }

private:
    Blocks(::foundation::os::Reservation reservation, ::foundation::os::CommittedRange const& source,
           ::foundation::os::CommittedRange const& target) noexcept
        : reservation_{std::move(reservation)}, source_{source}, target_{target} {}

    [[nodiscard]] static constexpr std::size_t whole_units_of(std::size_t bytes) noexcept {
        return (bytes + kBlockUnitBytes - 1) / kBlockUnitBytes * kBlockUnitBytes;
    }

    [[nodiscard]] static ::foundation::os::CommittedRange commit_part(::foundation::os::Reservation& reservation,
                                                                      std::size_t start, std::size_t bytes) noexcept {
        ::foundation::os::RangeStart const from =
            ::foundation::core::side_as<::foundation::os::side::RangeStart>(::foundation::core::ByteCount{start});
        ::foundation::os::ReservedRange const part = reservation.range(from, ::foundation::core::ByteCount{bytes})
                                                         .expect("a block is a whole count of pages in the range");
        return reservation.commit(part).expect("the host commits the pages of a block");
    }

    ::foundation::os::Reservation reservation_;
    ::foundation::os::CommittedRange source_;
    ::foundation::os::CommittedRange target_;
};

// The blocks of the rows up to the count largest.  The target block holds the
// room of a move up, whose target starts half its count after its source.
[[nodiscard]] Blocks allocate_blocks(std::size_t largest) noexcept {
    std::size_t const rooms = 2 * kRoomBytes + kPairRoomBytes;
    return Blocks::reserve(rooms + largest, rooms + largest + largest / 2, PageSize::Small);
}

// A copy whose two ranges have a slow distance on Zen (the rows at a slow
// distance).  The source starts 8 MiB into its block, so the target lies in the
// target block at each distance from 64 MiB on.
struct SlowCopy {
    std::size_t size = 0;
    std::size_t distance = 0;
};
inline constexpr std::size_t kSlowCopyCount = 2;
inline constexpr ::fixy::FixedArray<SlowCopy, kSlowCopyCount> kSlowCopies{
    SlowCopy{std::size_t{8} << 10, std::size_t{128} << 20}, SlowCopy{std::size_t{16} << 10, std::size_t{64} << 20}};
inline constexpr std::size_t kSlowSource = std::size_t{8} << 20;

[[nodiscard]] constexpr Spot spot_of(SlowCopy copy) noexcept {
    std::size_t const source = kSlowSource + kRoomBytes;
    return Spot{source + copy.distance - kBlockDistance, source, copy.size};
}

// The compares of typed data: the distance of the two ranges in a line is a
// multiple of 4 (the rows of the compare in the head comment).
inline constexpr std::size_t kTypedPairCount = 4;
inline constexpr ::fixy::FixedArray<OffsetPair, kTypedPairCount> kTypedPairs{OffsetPair{4, 0}, OffsetPair{8, 0},
                                                                             OffsetPair{16, 0}, OffsetPair{32, 0}};
inline constexpr std::size_t kTypedSizeCount = 6;
inline constexpr ::fixy::FixedArray<std::size_t, kTypedSizeCount> kTypedSizes{
    512, 1024, 2048, 4096, std::size_t{16} << 10, std::size_t{64} << 10};
inline constexpr std::size_t kTypedCompareCount = kTypedPairCount * kTypedSizeCount;

// The compares with one byte that differs: at an eighth of the count, at its half
// and at its last byte.
inline constexpr std::size_t kDifferencePairCount = 2;
inline constexpr ::fixy::FixedArray<OffsetPair, kDifferencePairCount> kDifferencePairs{OffsetPair{0, 0},
                                                                                       OffsetPair{8, 0}};
inline constexpr std::size_t kDifferenceSizeCount = 4;
inline constexpr ::fixy::FixedArray<std::size_t, kDifferenceSizeCount> kDifferenceSizes{256, 1024, 4096,
                                                                                        std::size_t{16} << 10};
inline constexpr std::size_t kDifferencePlaceCount = 3;
inline constexpr std::size_t kEarlyShare = 8;
inline constexpr std::size_t kFirstDifferenceCount =
    kDifferencePairCount * kDifferenceSizeCount * kDifferencePlaceCount;

// The count of samples, of warmup calls and of calls in a batch of a row,
// where a batch of 0 lets the harness pick it.  A long call fills a sample
// alone, and the harness then needs no pilot of the batch.
struct Sampling {
    std::size_t samples = 0;
    std::size_t warmup = 0;
    std::size_t batch = 0;
};

[[nodiscard]] constexpr Sampling sampling_of(std::size_t size) noexcept {
    if (size <= (std::size_t{64} << 10)) return Sampling{300, 100, 0};
    if (size <= (std::size_t{1} << 20)) return Sampling{100, 10, 1};
    if (size <= (std::size_t{8} << 20)) return Sampling{30, 3, 1};
    return Sampling{15, 2, 1};
}

// The chains (the head comment): the slots of a lap, and the count of the rows.
inline constexpr std::size_t kChainSlots = 16;
inline constexpr std::size_t kChainRowCount = 4;

// The doors of a chain.
enum class ChainDoor : std::uint8_t {
    Fixed,
    Direct,
    Glibc,
};
inline constexpr std::size_t kChainDoorCount = 3;
inline constexpr ::fixy::FixedArray<ChainDoor, kChainDoorCount> kChainDoors{ChainDoor::Fixed, ChainDoor::Direct,
                                                                            ChainDoor::Glibc};

[[nodiscard]] constexpr ::fixy::TextView name_of(ChainDoor door) noexcept {
    if (door == ChainDoor::Fixed) return ::fixy::TextView{"fixed"};
    if (door == ChainDoor::Direct) return ::fixy::TextView{"direct"};
    return ::fixy::TextView{"glibc"};
}

// The page copies (the head comment).  A source walks through a frame, and a cold
// target through a ring.
inline constexpr std::size_t kHugePageBytes = std::size_t{2} << 20;
inline constexpr std::size_t kFrameBytes = std::size_t{64} << 10;
inline constexpr std::size_t kRingBytes = std::size_t{64} << 20;
inline constexpr std::size_t kColdWarmupBytes = kRingBytes / 2;
inline constexpr std::size_t kWarmWarmupCalls = 1000;
inline constexpr std::size_t kPageCopySamples = 300;
inline constexpr std::size_t kPageCopySizeCount = 3;
inline constexpr ::fixy::FixedArray<std::size_t, kPageCopySizeCount> kPageCopySizes{
    std::size_t{4} << 10, std::size_t{16} << 10, std::size_t{64} << 10};
inline constexpr std::size_t kDistanceCount = 3;
inline constexpr ::fixy::FixedArray<std::size_t, kDistanceCount> kDistances{0, 256, 2048};

// The state of the target of a page copy.
enum class Warmth : std::uint8_t {
    Warm,
    Cold,
};
inline constexpr std::size_t kWarmthCount = 2;
inline constexpr ::fixy::FixedArray<Warmth, kWarmthCount> kWarmths{Warmth::Warm, Warmth::Cold};

// The doors of a page copy.
enum class PageDoor : std::uint8_t {
    Direct,
    Glibc,
    Loop,
};
inline constexpr std::size_t kPageDoorCount = 3;
inline constexpr ::fixy::FixedArray<PageDoor, kPageDoorCount> kPageDoors{PageDoor::Direct, PageDoor::Glibc,
                                                                         PageDoor::Loop};

[[nodiscard]] constexpr ::fixy::TextView name_of(Warmth warmth) noexcept {
    return warmth == Warmth::Warm ? ::fixy::TextView{"warm"} : ::fixy::TextView{"cold"};
}

[[nodiscard]] constexpr ::fixy::TextView name_of(PageSize pages) noexcept {
    return pages == PageSize::Small ? ::fixy::TextView{"small"} : ::fixy::TextView{"huge"};
}

[[nodiscard]] constexpr ::fixy::TextView name_of(PageDoor door) noexcept {
    if (door == PageDoor::Direct) return ::fixy::TextView{"direct"};
    if (door == PageDoor::Glibc) return ::fixy::TextView{"glibc"};
    return ::fixy::TextView{"loop"};
}

// The blocks of the page copies.  The source holds one huge page, because a
// smaller block has no place for one, and it uses the first 128 KiB of it: a
// frame, and the largest copy after its last page.  The target holds the ring,
// and a huge page for the largest distance and the largest copy.
struct PageBlocks {
    Blocks held;
    PageSize pages = PageSize::Small;
    std::size_t ring = 0;
};

[[nodiscard]] PageBlocks allocate_page_blocks(PageSize pages, std::size_t ring) noexcept {
    return PageBlocks{Blocks::reserve(kHugePageBytes, ring + kHugePageBytes, pages), pages, ring};
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[memory-symbol-rows]: the rows of the base call the hidden memcpy, memmove, memset and memcmp of the program through raw addresses of the blocks, as a caller of a C library does")

}  // namespace

extern "C" {
void bench_memory_ours_copy(void* to, void const* from, std::size_t size) noexcept;
void bench_memory_ours_move(void* to, void const* from, std::size_t size) noexcept;
void bench_memory_ours_fill(void* to, int value, std::size_t size) noexcept;
int bench_memory_ours_compare(void const* left, void const* right, std::size_t size) noexcept;
::foundation::os::RunEquality bench_memory_ours_equal(void const* left, void const* right, std::size_t size) noexcept;
void bench_memory_glibc_copy(void* to, void const* from, std::size_t size) noexcept;
void bench_memory_glibc_move(void* to, void const* from, std::size_t size) noexcept;
void bench_memory_glibc_fill(void* to, int value, std::size_t size) noexcept;
int bench_memory_glibc_compare(void const* left, void const* right, std::size_t size) noexcept;
int bench_memory_glibc_equal(void const* left, void const* right, std::size_t size) noexcept;
// The four symbols of the base under names that are no builtins, so the
// compiler cannot expand a call into its own form, such as a rep movsb in
// code that it compiles for size.  Each binds to the hidden symbol of the
// program.
void* bench_memory_symbol_copy(void* to, void const* from, std::size_t size) noexcept __asm__("memcpy");
void* bench_memory_symbol_move(void* to, void const* from, std::size_t size) noexcept __asm__("memmove");
void* bench_memory_symbol_fill(void* to, int value, std::size_t size) noexcept __asm__("memset");
int bench_memory_symbol_compare(void const* left, void const* right, std::size_t size) noexcept __asm__("memcmp");
}

namespace {

// The raw addresses of one row: the target and the source of the call, or the
// right and the left range of a compare.
struct Place {
    std::uint8_t* to = nullptr;
    std::uint8_t const* from = nullptr;
    std::size_t size = 0;
};

template <Kind kind>
[[nodiscard]] Place place_of(Blocks& blocks, Spot spot) noexcept {
    std::size_t const target_held = blocks.target().size();
    std::size_t const source_held = is_move(kind) ? target_held : blocks.source().size();
    CRUCIBLE_PRE(spot.target + spot.size <= target_held);
    CRUCIBLE_PRE(spot.source + spot.size <= source_held);
    return Place{::foundation::core::foreign_first(blocks.target()) + spot.target,
                 ::foundation::core::foreign_first(is_move(kind) ? blocks.target() : blocks.source()) + spot.source,
                 spot.size};
}

// The four calls of the hidden symbols of the program, and the equality of two runs.
// The body of each equality gives bits that are 0 for two equal ranges, and the program
// makes the one compare with 0 for each door, so the three doors pay the same for it.
// Each call takes its addresses from the place and its count from size.
struct DirectCalls {
    [[gnu::always_inline]] static void copy(Place const& place, std::size_t size) noexcept {
        static_cast<void>(bench_memory_symbol_copy(place.to, place.from, size));
    }
    [[gnu::always_inline]] static void move(Place const& place, std::size_t size) noexcept {
        static_cast<void>(bench_memory_symbol_move(place.to, place.from, size));
    }
    [[gnu::always_inline]] static void fill(Place const& place, std::size_t size) noexcept {
        static_cast<void>(bench_memory_symbol_fill(place.to, int{kFillByte}, size));
    }
    [[gnu::always_inline]] static int compare(Place const& place, std::size_t size) noexcept {
        return bench_memory_symbol_compare(place.from, place.to, size);
    }
    [[gnu::always_inline]] static bool equal(Place const& place, std::size_t size) noexcept {
        return ::foundation::os::equal_run<std::uint8_t>(place.from, place.to, size);
    }
};

struct OursCalls {
    [[gnu::always_inline]] static void copy(Place const& place, std::size_t size) noexcept {
        bench_memory_ours_copy(place.to, place.from, size);
    }
    [[gnu::always_inline]] static void move(Place const& place, std::size_t size) noexcept {
        bench_memory_ours_move(place.to, place.from, size);
    }
    [[gnu::always_inline]] static void fill(Place const& place, std::size_t size) noexcept {
        bench_memory_ours_fill(place.to, int{kFillByte}, size);
    }
    [[gnu::always_inline]] static int compare(Place const& place, std::size_t size) noexcept {
        return bench_memory_ours_compare(place.from, place.to, size);
    }
    [[gnu::always_inline]] static bool equal(Place const& place, std::size_t size) noexcept {
        return bench_memory_ours_equal(place.from, place.to, size).is_equal();
    }
};

struct GlibcCalls {
    [[gnu::always_inline]] static void copy(Place const& place, std::size_t size) noexcept {
        bench_memory_glibc_copy(place.to, place.from, size);
    }
    [[gnu::always_inline]] static void move(Place const& place, std::size_t size) noexcept {
        bench_memory_glibc_move(place.to, place.from, size);
    }
    [[gnu::always_inline]] static void fill(Place const& place, std::size_t size) noexcept {
        bench_memory_glibc_fill(place.to, int{kFillByte}, size);
    }
    [[gnu::always_inline]] static int compare(Place const& place, std::size_t size) noexcept {
        return bench_memory_glibc_compare(place.from, place.to, size);
    }
    [[gnu::always_inline]] static bool equal(Place const& place, std::size_t size) noexcept {
        return bench_memory_glibc_equal(place.from, place.to, size) == 0;
    }
};

// One call of the function of kind through Calls.  The count passes through
// a barrier at each call, so the compiler can neither expand the call nor
// merge two calls of one loop.  A compare gives its order.  An equality gives
// 0 for two equal ranges and 1 for two that differ, and each other function
// gives 0.  A copy, a fill and a move give no value that a sink can hold, so a
// memory barrier with no instruction stands after each.  It keeps the step of
// the timed loop behind the call, as the sink of a compare does.
template <class Calls, Kind kind>
[[gnu::always_inline]] inline int call_once(Place const& place) noexcept {
    std::size_t size = place.size;
    bench::do_not_optimize(size);
    if constexpr (kind == Kind::Copy) {
        Calls::copy(place, size);
        bench::clobber_memory();
        return 0;
    } else if constexpr (kind == Kind::Fill) {
        Calls::fill(place, size);
        bench::clobber_memory();
        return 0;
    } else if constexpr (kind == Kind::Compare) {
        int const order = Calls::compare(place, size);
        bench::do_not_optimize(order);
        return order;
    } else if constexpr (kind == Kind::Equal) {
        bool const is_same = Calls::equal(place, size);
        bench::do_not_optimize(is_same);
        return is_same ? 0 : 1;
    } else {
        Calls::move(place, size);
        bench::clobber_memory();
        return 0;
    }
}

template <class Calls, Kind kind>
[[nodiscard]] bench::Report measure_place(bench::RunName const& name, Place const place, Sampling const sampling) {
    bench::Run run{name};
    for (::fixy::CpuIndex const core : bench::env_core())
        static_cast<void>(run.core(core));
    static_cast<void>(
        run.samples(sampling.samples).warmup(sampling.warmup).batch(sampling.batch).max_wall_ms(kRowWallMs));
    return run.measure([place]() noexcept { static_cast<void>(call_once<Calls, kind>(place)); });
}

// The report of one door of one row under its name (the reports).
template <Kind kind>
[[nodiscard]] bench::Report measure_door(Door door, Blocks& blocks, Spot spot, bench::RunName const& name) {
    Place const place = place_of<kind>(blocks, spot);
    Sampling const sampling = sampling_of(spot.size);
    if (door == Door::Direct) return measure_place<DirectCalls, kind>(name, place, sampling);
    if (door == Door::Ours) return measure_place<OursCalls, kind>(name, place, sampling);
    return measure_place<GlibcCalls, kind>(name, place, sampling);
}

// One call of one door of one row, for the check.
template <Kind kind>
[[nodiscard]] int run_door_once(Door door, Blocks& blocks, Spot spot) noexcept {
    Place const place = place_of<kind>(blocks, spot);
    if (door == Door::Direct) return call_once<DirectCalls, kind>(place);
    if (door == Door::Ours) return call_once<OursCalls, kind>(place);
    return call_once<GlibcCalls, kind>(place);
}

// The plain loop of a page copy: blocks of four chunks of 64 bytes, each load of
// a block before its stores, up from the start.  The count is a multiple of a
// block.  GCC would turn such a loop into a call of memcpy, and the attribute
// keeps it a loop.
typedef std::uint8_t LoopChunk __attribute__((vector_size(64), aligned(1), may_alias));
inline constexpr std::size_t kLoopChunkBytes = sizeof(LoopChunk);
inline constexpr std::size_t kLoopBlockBytes = 4 * kLoopChunkBytes;

[[nodiscard, gnu::always_inline]] inline LoopChunk load_loop_chunk(Place const& place, std::size_t at) noexcept {
    return *static_cast<LoopChunk const*>(static_cast<void const*>(place.from + at));
}
[[gnu::always_inline]] inline void store_loop_chunk(Place const& place, std::size_t at,
                                                    LoopChunk const& chunk) noexcept {
    *static_cast<LoopChunk*>(static_cast<void*>(place.to + at)) = chunk;
}
[[gnu::noipa, gnu::optimize("no-tree-loop-distribute-patterns")]] void copy_with_loop(Place const place) noexcept {
    for (std::size_t at = 0; at < place.size; at += kLoopBlockBytes) {
        LoopChunk const first = load_loop_chunk(place, at);
        LoopChunk const second = load_loop_chunk(place, at + kLoopChunkBytes);
        LoopChunk const third = load_loop_chunk(place, at + 2 * kLoopChunkBytes);
        LoopChunk const fourth = load_loop_chunk(place, at + 3 * kLoopChunkBytes);
        store_loop_chunk(place, at, first);
        store_loop_chunk(place, at + kLoopChunkBytes, second);
        store_loop_chunk(place, at + 2 * kLoopChunkBytes, third);
        store_loop_chunk(place, at + 3 * kLoopChunkBytes, fourth);
    }
}

template <PageDoor door>
[[gnu::always_inline]] inline void copy_page_once(Place const& place) noexcept {
    if constexpr (door == PageDoor::Direct) {
        static_cast<void>(call_once<DirectCalls, Kind::Copy>(place));
    } else if constexpr (door == PageDoor::Glibc) {
        static_cast<void>(call_once<GlibcCalls, Kind::Copy>(place));
    } else {
        copy_with_loop(place);
    }
}

// The report of one door that copies the bytes of a place.  After each call the
// target moves by the count through the ring, and the source moves with it in
// its frame.  A ring of 0 keeps the place.
template <PageDoor door>
[[nodiscard]] bench::Report measure_page_place(bench::RunName const& name, Place const place, std::size_t const ring) {
    bench::Run run{name};
    for (::fixy::CpuIndex const core : bench::env_core())
        static_cast<void>(run.core(core));
    std::size_t const warmup = ring == 0 ? kWarmWarmupCalls : kColdWarmupBytes / place.size;
    static_cast<void>(run.samples(kPageCopySamples).warmup(warmup).batch(0).max_wall_ms(kRowWallMs));
    std::size_t walk = 0;
    return run.measure([&walk, place, ring]() noexcept {
        copy_page_once<door>(Place{place.to + walk, place.from + (walk & (kFrameBytes - 1)), place.size});
        walk += place.size;
        if (walk >= ring) walk = 0;
    });
}

[[nodiscard]] bench::Report measure_page_door(PageDoor door, bench::RunName const& name, Place const place,
                                              std::size_t ring) {
    if (door == PageDoor::Direct) return measure_page_place<PageDoor::Direct>(name, place, ring);
    if (door == PageDoor::Glibc) return measure_page_place<PageDoor::Glibc>(name, place, ring);
    return measure_page_place<PageDoor::Loop>(name, place, ring);
}

void run_page_door_once(PageDoor door, Place const place) noexcept {
    if (door == PageDoor::Direct) return copy_page_once<PageDoor::Direct>(place);
    if (door == PageDoor::Glibc) return copy_page_once<PageDoor::Glibc>(place);
    copy_page_once<PageDoor::Loop>(place);
}

// The place of a page copy at the start of the ring.
[[nodiscard]] Place page_place_of(PageBlocks& blocks, std::size_t size, std::size_t distance) noexcept {
    std::size_t const held = blocks.held.target().size();
    CRUCIBLE_PRE(distance + size <= held && size <= kFrameBytes);
    return Place{::foundation::core::foreign_first(blocks.held.target()) + distance,
                 ::foundation::core::foreign_first(blocks.held.source()), size};
}

// One lap of a chain: each copy of Bytes bytes reads the slot that the copy
// before it stored, and the last one stores into the first slot.
template <ChainDoor door, std::size_t Bytes>
[[gnu::always_inline]] inline void run_lap(Place const& first) noexcept {
    for (std::size_t slot = 0; slot < kChainSlots; ++slot) {
        Place const step{first.to + (slot + 1) % kChainSlots * Bytes, first.to + slot * Bytes, Bytes};
        if constexpr (door == ChainDoor::Fixed) {
            ::foundation::os::copy_fixed<Bytes, ::foundation::os::RunRelation::apart>(step.to, step.from);
            bench::clobber_memory();
        } else if constexpr (door == ChainDoor::Direct) {
            static_cast<void>(call_once<DirectCalls, Kind::Copy>(step));
        } else {
            static_cast<void>(call_once<GlibcCalls, Kind::Copy>(step));
        }
    }
}

template <std::size_t Bytes>
[[gnu::noipa]] void run_lap_once(ChainDoor door, Place const first) noexcept {
    if (door == ChainDoor::Fixed) return run_lap<ChainDoor::Fixed, Bytes>(first);
    if (door == ChainDoor::Direct) return run_lap<ChainDoor::Direct, Bytes>(first);
    run_lap<ChainDoor::Glibc, Bytes>(first);
}

// The report of the laps of one door.
template <ChainDoor door, std::size_t Bytes>
[[nodiscard]] bench::Report measure_lap(bench::RunName const& name, Place const first) {
    bench::Run run{name};
    for (::fixy::CpuIndex const core : bench::env_core())
        static_cast<void>(run.core(core));
    Sampling const sampling = sampling_of(kChainSlots * Bytes);
    static_cast<void>(
        run.samples(sampling.samples).warmup(sampling.warmup).batch(sampling.batch).max_wall_ms(kRowWallMs));
    return run.measure([first]() noexcept { run_lap<door, Bytes>(first); });
}

template <std::size_t Bytes>
[[nodiscard]] bench::Report measure_chain_door(ChainDoor door, bench::RunName const& name, Place const first) {
    if (door == ChainDoor::Fixed) return measure_lap<ChainDoor::Fixed, Bytes>(name, first);
    if (door == ChainDoor::Direct) return measure_lap<ChainDoor::Direct, Bytes>(name, first);
    return measure_lap<ChainDoor::Glibc, Bytes>(name, first);
}

// The place of the first slot of a chain, in the target block after its room.
[[nodiscard]] Place chain_place_of(Blocks& blocks, std::size_t size) noexcept {
    std::size_t const held = blocks.target().size();
    CRUCIBLE_PRE(kRoomBytes + kChainSlots * size <= held);
    return Place{::foundation::core::foreign_first(blocks.target()) + kRoomBytes,
                 ::foundation::core::foreign_first(blocks.target()) + kRoomBytes, size};
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The positions that the check of a call reads: the bytes that the call can
// write, with the guard bytes on each side.
struct Window {
    std::size_t first = 0;
    std::size_t end = 0;
};

[[nodiscard]] constexpr Window window_of(Kind kind, Spot spot) noexcept {
    std::size_t const low = is_move(kind) ? ::fixy::min(spot.target, spot.source) : spot.target;
    std::size_t const high = is_move(kind) ? ::fixy::max(spot.target, spot.source) : spot.target;
    return Window{low - kGuardBytes, high + spot.size + kGuardBytes};
}

// The byte of the target block at a position after a correct call, when the
// window held the target pattern before it.
[[nodiscard]] constexpr std::uint8_t expected_at(Kind kind, Spot spot, std::size_t position) noexcept {
    bool const is_written = position >= spot.target && position < spot.target + spot.size;
    if (!is_written) return target_pattern_at(position);
    if (kind == Kind::Fill) return kFillByte;
    std::size_t const from = spot.source + (position - spot.target);
    if (kind == Kind::Copy) return pattern_at(from);
    return target_pattern_at(from);
}

[[nodiscard]] constexpr int sign_of(int value) noexcept {
    if (value > 0) return 1;
    if (value < 0) return -1;
    return 0;
}

// Writes the bytes of the source range of a spot into its target range.
void write_equal_ranges(Blocks& blocks, Spot spot) noexcept {
    for (std::size_t index = 0; index < spot.size; ++index) {
        write_byte(blocks.target(), spot.target + index, pattern_at(spot.source + index));
    }
}

// The check of a compare: two equal ranges give 0, then a range that differs
// at its first and at its last byte gives the sign of the left byte less the
// right byte.
void check_compare(Blocks& blocks, Door door, Spot spot) noexcept {
    for (std::size_t const position : ::fixy::FixedArray<std::size_t, 2>{0, spot.size - 1}) {
        write_equal_ranges(blocks, spot);
        int const equal = run_door_once<Kind::Compare>(door, blocks, spot);
        if (equal != 0) {
            ::fixy::fatal("bench_memory: the {} compare of two equal ranges of {} bytes gave {}", name_of(door),
                          spot.size, equal);
        }
        std::uint8_t const left = pattern_at(spot.source + position);
        std::uint8_t const right = ::fixy::wrapping_narrow<std::uint8_t>(left + 0x80U);
        write_byte(blocks.target(), spot.target + position, right);
        int const expected = left < right ? -1 : 1;
        int const order = run_door_once<Kind::Compare>(door, blocks, spot);
        if (sign_of(order) != expected) {
            ::fixy::fatal("bench_memory: the {} compare of {} bytes that differ at byte {} gave {}, not the sign {}",
                          name_of(door), spot.size, position, order, expected);
        }
    }
}

// The check of an equality: two equal ranges are equal, and a range that differs at
// its first, at its middle or at its last byte is not.
void check_equal(Blocks& blocks, Door door, Spot spot) noexcept {
    for (std::size_t const position : ::fixy::FixedArray<std::size_t, 3>{0, spot.size / 2, spot.size - 1}) {
        write_equal_ranges(blocks, spot);
        if (run_door_once<Kind::Equal>(door, blocks, spot) != 0) {
            ::fixy::fatal("bench_memory: the {} equality of two equal ranges of {} bytes found a difference",
                          name_of(door), spot.size);
        }
        std::uint8_t const left = pattern_at(spot.source + position);
        write_byte(blocks.target(), spot.target + position, ::fixy::wrapping_narrow<std::uint8_t>(left + 0x80U));
        if (run_door_once<Kind::Equal>(door, blocks, spot) == 0) {
            ::fixy::fatal("bench_memory: the {} equality of {} bytes that differ at byte {} found no difference",
                          name_of(door), spot.size, position);
        }
    }
}

// One call of one door at one spot, and the compare of each byte of its
// window with the definition.  Complexity: linear in the count.
template <Kind kind>
void check_spot(Blocks& blocks, Door door, Spot spot) noexcept {
    Window const window = window_of(kind, spot);
    for (std::size_t position = window.first; position < window.end; ++position) {
        write_byte(blocks.target(), position, target_pattern_at(position));
    }
    if constexpr (kind == Kind::Compare) {
        check_compare(blocks, door, spot);
    } else if constexpr (kind == Kind::Equal) {
        check_equal(blocks, door, spot);
    } else {
        static_cast<void>(run_door_once<kind>(door, blocks, spot));
        for (std::size_t position = window.first; position < window.end; ++position) {
            std::uint8_t const written = byte_at(blocks.target(), position);
            std::uint8_t const expected = expected_at(kind, spot, position);
            if (written != expected) {
                ::fixy::fatal("bench_memory: the {} {} of {} bytes from offset {} to offset {} wrote {} at {}, and "
                              "the definition gives {}",
                              name_of(door), name_of(kind), spot.size, spot.source, spot.target, written, position,
                              expected);
            }
        }
    }
}

template <Kind kind>
void check_kind(Blocks& blocks, std::size_t largest) noexcept {
    for (std::size_t const size : kSizes) {
        if (size > largest) continue;
        for (OffsetPair const pair : kPairs) {
            for (Door const door : kDoors) {
                check_spot<kind>(blocks, door, spot_of(kind, size, pair));
            }
        }
    }
}

// The check of each door of each function at each count up to largest.  It
// is noipa, so its cold paths stay out of main.  Complexity: linear in the
// sum of the counts, for each pair and each door.
[[gnu::noipa]] void check_doors(Blocks& blocks, std::size_t largest) noexcept {
    check_kind<Kind::Copy>(blocks, largest);
    check_kind<Kind::MoveUp>(blocks, largest);
    check_kind<Kind::MoveDown>(blocks, largest);
    check_kind<Kind::Fill>(blocks, largest);
    check_kind<Kind::Compare>(blocks, largest);
    check_kind<Kind::Equal>(blocks, largest);
}

// One call of each door of each page copy, and the compare of each byte of the
// target and of the bytes beside it.  Complexity: linear in the sum of the
// counts, for each distance and each door.
[[gnu::noipa]] void check_page_copies(PageBlocks& blocks) noexcept {
    for (std::size_t const size : kPageCopySizes) {
        for (std::size_t const distance : kDistances) {
            std::size_t const end = distance + size + kGuardBytes;
            for (PageDoor const door : kPageDoors) {
                std::size_t position = 0;
                for (std::uint8_t& byte : blocks.held.target().window(0, end).expect("the target holds each row")) {
                    byte = target_pattern_at(position);
                    ++position;
                }
                run_page_door_once(door, page_place_of(blocks, size, distance));
                position = 0;
                for (std::uint8_t const byte :
                     blocks.held.target().window(0, end).expect("the target holds each row")) {
                    bool const is_copied = position >= distance && position < distance + size;
                    std::uint8_t const expected =
                        is_copied ? pattern_at(position - distance) : target_pattern_at(position);
                    if (byte != expected) {
                        ::fixy::fatal("bench_memory: the {} page copy of {} bytes at the distance {} wrote {} at {}, "
                                      "and the definition gives {}",
                                      name_of(door), size, distance, byte, position, expected);
                    }
                    ++position;
                }
            }
        }
    }
}

// One lap of each door of a chain, and the compare of each slot with the bytes
// that the first slot had before it.  The bytes beside the slots keep theirs.
template <std::size_t Bytes>
[[gnu::noipa]] void check_chain(Blocks& blocks) noexcept {
    std::size_t const end = kRoomBytes + kChainSlots * Bytes;
    for (ChainDoor const door : kChainDoors) {
        for (std::size_t position = kRoomBytes - kGuardBytes; position < end + kGuardBytes; ++position)
            write_byte(blocks.target(), position, target_pattern_at(position));
        run_lap_once<Bytes>(door, chain_place_of(blocks, Bytes));
        for (std::size_t position = kRoomBytes - kGuardBytes; position < end + kGuardBytes; ++position) {
            bool const is_in_slot = position >= kRoomBytes && position < end;
            std::size_t const from = is_in_slot ? kRoomBytes + (position - kRoomBytes) % Bytes : position;
            std::uint8_t const written = byte_at(blocks.target(), position);
            if (written != target_pattern_at(from)) {
                ::fixy::fatal("bench_memory: the {} chain of {} bytes wrote {} at {}, and the definition gives {}",
                              name_of(door), Bytes, written, position, target_pattern_at(from));
            }
        }
    }
}

// The p50 and the p99 of each round of one door of a row, its largest time,
// and the largest step of the grid of a round: the least step of the TSC
// over the calls of a sample, the least change of a time of the round.  The
// reports are the ones of the rounds, in their order.
struct DoorRounds {
    ::fixy::FixedArray<double, kRounds> p50{};
    ::fixy::FixedArray<double, kRounds> p99{};
    ::fixy::FixedList<bench::Report, kRounds> reports{};
    double max = 0.0;
    double step = 0.0;
};

struct RowRounds {
    DoorRounds direct{};
    DoorRounds ours{};
    DoorRounds glibc{};
};

[[nodiscard]] DoorRounds& rounds_of(RowRounds& row, Door door) noexcept {
    if (door == Door::Direct) return row.direct;
    if (door == Door::Ours) return row.ours;
    return row.glibc;
}

void record(DoorRounds& rounds, std::size_t round, bench::Report report) noexcept {
    rounds.p50.set(round_at(round), report.pct.p50);
    rounds.p99.set(round_at(round), report.pct.p99);
    if (report.pct.max > rounds.max) rounds.max = report.pct.max;
    double const step = bench::Timer::to_ns(bench::Timer::grain_cycles())
                      / static_cast<double>(::fixy::max(std::size_t{1}, report.batch));
    if (step > rounds.step) rounds.step = step;
    bench::add_report(rounds.reports, std::move(report));
}

// The middle round of a door: as many rounds have a smaller p50 as a larger
// one.  Of two rounds with one p50, the earlier one counts as the smaller.
[[nodiscard]] RoundIndex middle_round_of(::fixy::FixedArray<double, kRounds> const& p50) noexcept {
    for (std::size_t candidate = 0; candidate < kRounds; ++candidate) {
        double const time = p50.at(round_at(candidate));
        std::size_t smaller = 0;
        for (std::size_t other = 0; other < kRounds; ++other) {
            double const other_time = p50.at(round_at(other));
            if (other_time < time || (!(time < other_time) && other < candidate)) ++smaller;
        }
        if (smaller == kRounds / 2) return round_at(candidate);
    }
    ::fixy::fatal("bench_memory: the rounds of a door have no middle one, so a time is not a number");
}

[[nodiscard]] bench::Percentiles percentiles_of(::fixy::FixedArray<double, kRounds> const& values) noexcept {
    ::fixy::HeapArray<double> samples = ::fixy::mint_heap_array_with<double>(
        eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<kRounds>(),
        [&values](std::size_t index) noexcept { return values.at(round_at(index)); });
    return bench::Percentiles::compute(samples);
}

// The summary of the rounds of one door (the head comment), and the step of
// its grid (DoorRounds).
struct DoorSummary {
    double p50 = 0.0;
    double p99 = 0.0;
    double max = 0.0;
    double spread = 0.0;
    double step = 0.0;
};

[[nodiscard]] DoorSummary summary_of(DoorRounds const& rounds) noexcept {
    bench::Percentiles const p50 = percentiles_of(rounds.p50);
    bench::Percentiles const p99 = percentiles_of(rounds.p99);
    if (!(p50.min > 0.0)) ::fixy::fatal("bench_memory: a round of a door gave no time");
    return DoorSummary{p50.p50, p99.p50, rounds.max, p50.max - p50.min, rounds.step};
}

// The floors of one core in MB/s of the bytes that a stream reads and
// writes, or 0 with no measured profile.  The floor of a write and of a copy
// is the larger rate of its plain stores and of its stores past the caches.
struct Floors {
    double read = 0.0;
    double write = 0.0;
    double copy = 0.0;
};

[[nodiscard]] Floors floors_of_host() noexcept {
    using ::fixy::topology::HostProfile;
    return ::fixy::concurrent::ParallelismRule::with_host_profile(
        [](HostProfile const& profile) noexcept {
            if (profile.origin() != ::fixy::topology::ProfileOrigin::Measured) return Floors{};
            ::fixy::topology::StreamBandwidth const core = profile.bandwidth(::fixy::topology::BandwidthScope::Core);
            if (core.threads.raw() == 0) return Floors{};
            return Floors{static_cast<double>(core.read.raw()), static_cast<double>(core.write_floor().raw()),
                          static_cast<double>(core.copy_floor().raw())};
        },
        []() noexcept { return Floors{}; });
}

[[nodiscard]] constexpr double floor_of(Kind kind, Floors floors) noexcept {
    if (kind == Kind::Fill) return floors.write;
    if (is_read_only(kind)) return floors.read;
    return floors.copy;
}

// The bytes that one call reads and writes.
[[nodiscard]] constexpr std::size_t traffic_of(Kind kind, std::size_t size) noexcept {
    return kind == Kind::Fill ? size : 2 * size;
}

// The MB/s of the bytes of one call of the kind in ns.
[[nodiscard]] double rate_of(Kind kind, std::size_t size, double nanoseconds) noexcept {
    return static_cast<double>(traffic_of(kind, size)) * 1000.0 / nanoseconds;
}

// The floor of a row: the speed of light of one call on one core, from the
// measures of the calibration in the host profile.  A call moves its bytes:
// a compare reads 2n, a copy and a move read n and write n, and a fill writes
// n.  Its working set is each byte that it touches: 2n for a compare and a
// copy, n for a fill, and the span of the two ranges of a move in its one
// block, at most 2n.  The ladder of its access pattern gives the rate of one
// core at that set, rounded down to a power of two: two reads for a compare,
// and the faster of the plain form and of the form past the caches for a
// copy, a move and a fill.  A smaller set is at least as fast, so the rate
// of the point is at least the rate of the call.  Each ladder is a measure of
// bench_host_calibrate with the minimal loop of its pattern (the ladders of
// fixy/os/HostProfile.h), and no number comes from a table or from a body of
// the memory symbols.  The floor is the larger of the time of the bytes at
// that rate and, for a small row that loads, one load-to-use latency of the
// cache of level 1.  The latency comes from a chase of integer loads, and a
// vector load of Zen 4 takes more cycles (AMD 57647), so the latency is a
// lower bound of the vector path of a compare, as a floor must be, and not
// the latency of a vector load.
//
// The clock of the core bounds the rate of a set in the caches and the
// latency, and the clock moves with the load of the host.  So a cache point
// and the latency are in cycles of the core, and a row takes them at the
// clock that the bench reads before the rows of its count
// (CoreClock::measure_now of bench/bench_harness.h).  A point past the
// caches is in MB/s, because the clock of the core does not bound the
// memory.  The bench prints the floor in ns and in cycles of the core, the
// set of its point, the clock, and the share of the floor in the time of
// each door.  A share above 1 names a wrong floor, and a warning line says
// so.  The bench judges no verdict on the floor.
struct FloorFacts {
    ::fixy::FixedArray<::fixy::topology::RateLadder, ::fixy::topology::ladder_kind_count> ladders{};
    std::uint32_t load_to_use_mc = 0;
};

// The access patterns of the ladders, in the order of their enumerators.
inline constexpr ::fixy::FixedArray<::fixy::topology::LadderKind, ::fixy::topology::ladder_kind_count> kLadderKinds{
    ::fixy::topology::LadderKind::TwoReads, ::fixy::topology::LadderKind::Copy,
    ::fixy::topology::LadderKind::CopyPastCaches, ::fixy::topology::LadderKind::Fill,
    ::fixy::topology::LadderKind::FillPastCaches};

// The ladder of an access pattern.
[[nodiscard]] constexpr ::fixy::topology::RateLadder ladder_of(FloorFacts const& facts,
                                                               ::fixy::topology::LadderKind kind) noexcept {
    return facts.ladders.at(::fixy::Index<::fixy::topology::ladder_kind_count>::check(static_cast<std::size_t>(kind))
                                .expect("a kind of the enumeration"));
}

// True when each ladder holds the same points and the same cache points,
// each with a rate, and the latency has a measure, so each row has a floor.
[[nodiscard]] constexpr bool is_complete(FloorFacts const& facts) noexcept {
    ::fixy::topology::RateLadder const reads = ladder_of(facts, ::fixy::topology::LadderKind::TwoReads);
    if (reads.points == 0) return false;
    for (::fixy::topology::RateLadder const& ladder : facts.ladders) {
        if (ladder.points != reads.points || ladder.cache_points != reads.cache_points) return false;
        for (std::size_t point = 0; point < ladder.points; ++point) {
            if (ladder.raw_at(point) == 0) return false;
        }
    }
    return facts.load_to_use_mc > 0;
}

// The bytes that one call of a kind on a count reads and writes: n for a
// fill, and 2n for each other kind.
[[nodiscard]] constexpr std::uint64_t traffic_of_call(Kind kind, std::size_t size) noexcept {
    return kind == Kind::Fill ? std::uint64_t{size} : ::fixy::strict_mul(std::uint64_t{2}, std::uint64_t{size});
}

// The working set of one call at a spot: each byte that it touches.  A move
// reads and writes in one block, so its set is the span of its two ranges,
// at most its traffic.  The set of each other kind is its traffic.
[[nodiscard]] constexpr std::uint64_t set_of_call(Kind kind, Spot spot) noexcept {
    std::uint64_t const traffic = traffic_of_call(kind, spot.size);
    if (!is_move(kind)) return traffic;
    std::size_t const apart =
        ::fixy::strict_sub(::fixy::max(spot.target, spot.source), ::fixy::min(spot.target, spot.source));
    return ::fixy::min(traffic, ::fixy::strict_add(std::uint64_t{spot.size}, std::uint64_t{apart}));
}

// The floor of one call in ns, and the working set of its point.
struct CallFloor {
    double ns = 0.0;
    std::uint64_t point_set = 0;
};

// The ns of bytes at a rate in MB/s, which is a count of bytes in each
// microsecond.
[[nodiscard]] constexpr double ns_of(std::uint64_t bytes, ::fixy::topology::MegabytesPerSecond rate) noexcept {
    return static_cast<double>(bytes) * 1000.0 / static_cast<double>(rate.raw());
}

// The faster rate of two ladders at a working set for a core at a clock.
[[nodiscard]] constexpr ::fixy::topology::MegabytesPerSecond faster_of(::fixy::topology::RateLadder const& plain,
                                                                       ::fixy::topology::RateLadder const& past,
                                                                       std::uint64_t set,
                                                                       ::fixy::topology::Megahertz clock) noexcept {
    ::fixy::topology::MegabytesPerSecond const plain_rate = plain.rate_of_set(set, clock);
    ::fixy::topology::MegabytesPerSecond const past_rate = past.rate_of_set(set, clock);
    return plain_rate.raw() < past_rate.raw() ? past_rate : plain_rate;
}

// The floor of one call of a kind at a spot for a core at a clock, from
// complete facts (the floor of a row).  Thousandths of a cycle over millions
// of cycles in a second is ns.  Complexity: at most one step for each point
// of a ladder.
[[nodiscard]] constexpr CallFloor floor_of_call(FloorFacts const& facts, Kind kind, Spot spot, bool is_small,
                                                ::fixy::topology::Megahertz clock) noexcept {
    using ::fixy::topology::LadderKind;
    std::uint64_t const set = set_of_call(kind, spot);
    ::fixy::topology::RateLadder const reads = ladder_of(facts, LadderKind::TwoReads);
    ::fixy::topology::MegabytesPerSecond rate = reads.rate_of_set(set, clock);
    if (kind == Kind::Fill) {
        rate = faster_of(ladder_of(facts, LadderKind::Fill), ladder_of(facts, LadderKind::FillPastCaches), set, clock);
    } else if (!is_read_only(kind)) {
        rate = faster_of(ladder_of(facts, LadderKind::Copy), ladder_of(facts, LadderKind::CopyPastCaches), set, clock);
    }
    bool const is_load = kind != Kind::Fill;
    double const latency_ns =
        is_small && is_load ? static_cast<double>(facts.load_to_use_mc) / static_cast<double>(clock.raw()) : 0.0;
    return CallFloor{.ns = ::fixy::max(ns_of(traffic_of_call(kind, spot.size), rate), latency_ns),
                     .point_set = ::fixy::topology::RateLadder::set_of_point(reads.point_of_set(set))};
}

// The facts of the floors of the rows from the host profile, or facts with
// no measure for no measured profile.
[[nodiscard]] FloorFacts floor_facts_of_host() noexcept {
    using ::fixy::topology::HostProfile;
    return ::fixy::concurrent::ParallelismRule::with_host_profile(
        [](HostProfile const& profile) noexcept {
            if (profile.origin() != ::fixy::topology::ProfileOrigin::Measured) return FloorFacts{};
            FloorFacts facts{};
            for (::fixy::Index<::fixy::topology::ladder_kind_count> const at :
                 ::fixy::IndexRange<::fixy::topology::ladder_kind_count>{}) {
                facts.ladders.set(at, profile.ladder(kLadderKinds.at(at)));
            }
            facts.load_to_use_mc = profile.load_to_use().match(
                [](::fixy::topology::Millicycles latency) noexcept { return latency.raw(); },
                []() noexcept { return std::uint32_t{0}; });
            return facts;
        },
        []() noexcept { return FloorFacts{}; });
}

// The clock of the core of the calling thread at this moment, in MHz
// (CoreClock::measure_now of bench/bench_harness.h), at least 1.
[[nodiscard]] ::fixy::topology::Megahertz clock_now() noexcept {
    double const cycles_per_ns = bench::CoreClock::measure_now();
    return ::fixy::topology::Megahertz{
        ::fixy::max(std::uint32_t{1}, ::fixy::saturating_narrow<std::uint32_t>(cycles_per_ns * 1000.0 + 0.5))};
}

// The cycles of the core in ns at a clock in MHz.
[[nodiscard]] constexpr double cycles_in(double ns, ::fixy::topology::Megahertz clock) noexcept {
    return ns * static_cast<double>(clock.raw()) / 1000.0;
}

// The facts of the verdict: the smallest count of a large row, the floors
// of one core, and the facts of the floor of a row.
struct Judge {
    std::size_t large_from = 0;
    Floors floors{};
    FloorFacts floor_facts{};
};

// The verdict of each class of one function: its count of rows and of rows
// that miss, and the worst row of each measure.  A ratio is the judged door
// over glibc, and a spread is a share of the p50 of its door.
struct ClassTally {
    std::size_t rows = 0;
    std::size_t misses = 0;
    double worst_p50 = 0.0;
    double worst_p99 = 0.0;
    double worst_max = 0.0;
    double widest_spread = 0.0;
};

// One row that misses.
struct MissRow {
    Kind kind = Kind::Copy;
    std::size_t size = 0;
    OffsetPair pair{};
    bool is_slow_at_p50 = false;
    bool is_slow_at_p99 = false;
    bool is_below_floor = false;
    // A door beat the floor of the row by more than its noise (is_floor_beaten).
    bool is_floor_beaten = false;
};

inline constexpr std::size_t kRowCount = kKindCount * kSizeCount * kPairCount;

struct Tallies {
    ::fixy::FixedArray<ClassTally, kKindCount * kClassCount> classes{};
    ::fixy::FixedList<MissRow, kRowCount> misses{};
    // The rows whose floor is above the p50 of a door: a wrong floor.
    std::size_t floors_above = 0;
};

[[nodiscard]] std::size_t class_of(std::size_t size) noexcept {
    std::size_t index = 0;
    for (std::size_t const end : kClassEnds) {
        if (size <= end) return index;
        ++index;
    }
    ::fixy::fatal("bench_memory: the count {} is past the last class", size);
}

[[nodiscard]] TallyIndex tally_of_class(Kind kind, std::size_t group) noexcept {
    std::size_t const first = ::fixy::strict_mul(static_cast<std::size_t>(kind), kClassCount);
    return TallyIndex::check(::fixy::strict_add(first, group)).expect("a kind and a class lie below the tallies");
}

[[nodiscard]] TallyIndex tally_at(Kind kind, std::size_t size) noexcept { return tally_of_class(kind, class_of(size)); }

[[nodiscard]] double larger_of(double known, double candidate) noexcept {
    return candidate > known ? candidate : known;
}

// The line of one door: its times in ns, the step of its grid, and its p50
// in cycles of the core at the clock of its count.
void print_door(::fixy::TextView name, DoorSummary const& summary, ::fixy::topology::Megahertz clock) noexcept {
    bench::print("  {} p50={} p99={} max={} spread={} step={} cyc={}", name, ::fixy::Fixed<2>{summary.p50},
                 ::fixy::Fixed<2>{summary.p99}, ::fixy::Fixed<2>{summary.max}, ::fixy::Fixed<2>{summary.spread},
                 ::fixy::Fixed<3>{summary.step}, ::fixy::Fixed<1>{cycles_in(summary.p50, clock)});
}

// True when a door beats the floor of its row by more than the noise of the
// door: the larger of its spread and of the step of its grid.  Such a floor
// is wrong, so the row misses.  A share above 1 within that noise gives only
// the warning line.
[[nodiscard]] constexpr bool is_floor_beaten(CallFloor const& floor, DoorSummary const& door) noexcept {
    return floor.ns > door.p50 + ::fixy::max(door.spread, door.step);
}

// The line of the floor of a row: its ns, its cycles of the core, the
// working set of its point, the clock of its count, and the share of the
// floor in the p50 of each door.  The line gives true when a share is above
// 1, which names a wrong floor.
[[nodiscard]] bool print_floor(CallFloor const& floor, DoorSummary const& ours, DoorSummary const& direct,
                               DoorSummary const& glibc, ::fixy::topology::Megahertz clock) noexcept {
    double const ours_share = floor.ns / ours.p50;
    double const direct_share = floor.ns / direct.p50;
    double const glibc_share = floor.ns / glibc.p50;
    bench::print("  floor={} ns {} cyc set {} B clock {} MHz share ours={} direct={} glibc={}",
                 ::fixy::Fixed<2>{floor.ns}, ::fixy::Fixed<1>{cycles_in(floor.ns, clock)}, floor.point_set, clock.raw(),
                 ::fixy::Fixed<3>{ours_share}, ::fixy::Fixed<3>{direct_share}, ::fixy::Fixed<3>{glibc_share});
    return ours_share > 1.0 || direct_share > 1.0 || glibc_share > 1.0;
}

// The verdict of one row at the clock of its count, its line, and its part
// of the tallies.
void judge_row(Kind kind, Spot spot, OffsetPair pair, ::fixy::topology::Megahertz clock, RowRounds const& rounds,
               Judge const& judge, Tallies& tallies) noexcept {
    DoorSummary const direct = summary_of(rounds.direct);
    DoorSummary const ours = summary_of(rounds.ours);
    DoorSummary const glibc = summary_of(rounds.glibc);
    bool const is_through_plt = spot.size <= kPltEdge;
    DoorSummary const judged = is_through_plt ? ours : direct;
    double const allowance = larger_of(judged.spread, glibc.spread);
    double const p50_ratio = judged.p50 / glibc.p50;
    double const p99_ratio = judged.p99 / glibc.p99;
    MissRow row{.kind = kind,
                .size = spot.size,
                .pair = pair,
                .is_slow_at_p50 = judged.p50 > glibc.p50 + allowance,
                .is_slow_at_p99 = judged.p99 > kP99Margin * glibc.p99,
                .is_below_floor = false};
    bench::print("{} {} B ({},{})", name_of(kind), spot.size, pair.target, pair.source);
    print_door(::fixy::TextView{"direct"}, direct, clock);
    print_door(::fixy::TextView{"ours"}, ours, clock);
    print_door(::fixy::TextView{"glibc"}, glibc, clock);
    bench::print("  {}/glibc p50={} p99={}", is_through_plt ? ::fixy::TextView{"ours"} : ::fixy::TextView{"direct"},
                 ::fixy::Fixed<3>{p50_ratio}, ::fixy::Fixed<3>{p99_ratio});
    double const floor = floor_of(kind, judge.floors);
    if (spot.size >= judge.large_from && floor > 0.0) {
        double const rate = rate_of(kind, spot.size, direct.p50);
        row.is_below_floor = rate < kFloorShare * floor;
        bench::print("  MB/s direct={} glibc={} floor={} to floor={}", ::fixy::Fixed<0>{rate},
                     ::fixy::Fixed<0>{rate_of(kind, spot.size, glibc.p50)}, ::fixy::Fixed<0>{floor},
                     ::fixy::Fixed<3>{rate / floor});
    }
    bool is_floor_above = false;
    if (is_complete(judge.floor_facts)) {
        CallFloor const call_floor = floor_of_call(judge.floor_facts, kind, spot, is_through_plt, clock);
        is_floor_above = print_floor(call_floor, ours, direct, glibc, clock);
        row.is_floor_beaten = is_floor_beaten(call_floor, ours) || is_floor_beaten(call_floor, direct)
                           || is_floor_beaten(call_floor, glibc);
    }
    bool const is_miss = row.is_slow_at_p50 || row.is_slow_at_p99 || row.is_below_floor || row.is_floor_beaten;
    bench::print("  {}\n", is_miss ? ::fixy::TextView{"miss"} : ::fixy::TextView{"pass"});
    if (is_floor_above) {
        bench::print("bench_memory: warning: the floor of {} {} B ({},{}) at {} MHz is above the p50 of a door, so "
                     "the floor is wrong\n",
                     name_of(kind), spot.size, pair.target, pair.source, clock.raw());
        ++tallies.floors_above;
    }
    TallyIndex const index = tally_at(kind, spot.size);
    ClassTally tally = tallies.classes.at(index);
    tally.rows += 1;
    tally.misses += is_miss ? 1 : 0;
    tally.worst_p50 = larger_of(tally.worst_p50, p50_ratio);
    tally.worst_p99 = larger_of(tally.worst_p99, p99_ratio);
    tally.worst_max = larger_of(tally.worst_max, judged.max / glibc.max);
    tally.widest_spread = larger_of(tally.widest_spread, judged.spread / judged.p50);
    tallies.classes.set(index, tally);
    if (is_miss) static_cast<void>(tallies.misses.append(row).expect("each row of the bench fits the list"));
}

// The reports of each door of each row and of each page copy (the reports).
inline constexpr std::size_t kPageCopyCount = kPageSizeCount * kPageCopySizeCount * kDistanceCount * kWarmthCount;
inline constexpr std::size_t kReadOnlyKindCount = 2;
inline constexpr std::size_t kSideRowCount =
    kSlowCopyCount + kChainRowCount + kReadOnlyKindCount * (kTypedCompareCount + kFirstDifferenceCount);
using RowReports =
    ::fixy::FixedList<bench::Report, (kRowCount + kSideRowCount) * kDoorCount + kPageCopyCount * kPageDoorCount>;

// Moves the report of the middle round of each door of a row into the list.
void keep_reports(RowReports& reports, RowRounds& rounds) noexcept {
    for (Door const door : kDoors) {
        DoorRounds& found = rounds_of(rounds, door);
        bench::add_report(
            reports, found.reports.remove(middle_round_of(found.p50)).expect("each round of a door gave its report"));
    }
}

// The rows of one function: each count, each pair of offsets, five rounds
// of each door.  A row of a compare or of an equality first writes the bytes
// of its source range into its target range.
template <Kind kind>
void run_rows(Blocks& blocks, Judge const& judge, Tallies& tallies, RowReports& reports) {
    for (std::size_t const size : kSizes) {
        ::fixy::topology::Megahertz const clock = clock_now();
        for (OffsetPair const pair : kPairs) {
            Spot const spot = spot_of(kind, size, pair);
            if constexpr (is_read_only(kind)) write_equal_ranges(blocks, spot);
            RowRounds rounds{};
            for (std::size_t round = 0; round < kRounds; ++round) {
                for (std::size_t step = 0; step < kDoorCount; ++step) {
                    Door const door = kDoors.at(door_at((round + step) % kDoorCount));
                    bench::RunName const name = bench::format_name("{} {} B ({},{}) {}", name_of(kind), size,
                                                                   pair.target, pair.source, name_of(door));
                    record(rounds_of(rounds, door), round, measure_door<kind>(door, blocks, spot, name));
                }
            }
            judge_row(kind, spot, pair, clock, rounds, judge, tallies);
            keep_reports(reports, rounds);
        }
    }
}

// The bytes that one call copies in one ns.
[[nodiscard]] double bytes_per_ns(std::size_t size, DoorSummary const& summary) noexcept {
    return static_cast<double>(size) / summary.p50;
}

// A row with no verdict: five rounds of each door at the spot, the line of the
// row, and its reports.  The rate counts the bytes that a call reads or writes.
template <Kind kind>
void run_side_row(Blocks& blocks, Spot spot, std::size_t bytes, bench::RunName const& row, RowReports& reports) {
    RowRounds rounds{};
    for (std::size_t round = 0; round < kRounds; ++round) {
        for (std::size_t step = 0; step < kDoorCount; ++step) {
            Door const door = kDoors.at(door_at((round + step) % kDoorCount));
            bench::RunName const name = bench::format_name("{} {}", row.view(), name_of(door));
            record(rounds_of(rounds, door), round, measure_door<kind>(door, blocks, spot, name));
        }
    }
    bench::print("{}", row.view());
    for (Door const door : kDoors) {
        DoorSummary const summary = summary_of(rounds_of(rounds, door));
        bench::print("  {} p50={} ns spread={} {} B/ns", name_of(door), ::fixy::Fixed<2>{summary.p50},
                     ::fixy::Fixed<2>{summary.spread}, ::fixy::Fixed<1>{bytes_per_ns(bytes, summary)});
    }
    bench::print("\n");
    keep_reports(reports, rounds);
}

// The rows at a slow distance, after the check of each door.  They need the
// blocks of the largest count.
void run_slow_copies(Blocks& blocks, RowReports& reports) {
    for (SlowCopy const copy : kSlowCopies) {
        Spot const spot = spot_of(copy);
        for (Door const door : kDoors)
            check_spot<Kind::Copy>(blocks, door, spot);
        bench::RunName const row =
            bench::format_name("slow distance copy {} B +{} MiB", copy.size, copy.distance / (std::size_t{1} << 20));
        run_side_row<Kind::Copy>(blocks, spot, copy.size, row, reports);
    }
}

// The rounds of the doors of a chain.
struct ChainRounds {
    DoorRounds fixed{};
    DoorRounds direct{};
    DoorRounds glibc{};
};

[[nodiscard]] DoorRounds& rounds_of(ChainRounds& row, ChainDoor door) noexcept {
    if (door == ChainDoor::Fixed) return row.fixed;
    if (door == ChainDoor::Direct) return row.direct;
    return row.glibc;
}

// One row of the chains, after the check of its doors: five rounds of each door,
// its line, and the report of the middle round of each door.
template <std::size_t Bytes>
void run_chain(Blocks& blocks, RowReports& reports) {
    check_chain<Bytes>(blocks);
    Place const first = chain_place_of(blocks, Bytes);
    bench::RunName const row = bench::format_name("chain copy {} B", Bytes);
    ChainRounds rounds{};
    for (std::size_t round = 0; round < kRounds; ++round) {
        for (std::size_t step = 0; step < kChainDoorCount; ++step) {
            ChainDoor const door =
                kChainDoors.at(::fixy::Index<kChainDoorCount>::check((round + step) % kChainDoorCount)
                                   .expect("a rest is below its divisor"));
            bench::RunName const name = bench::format_name("{} {}", row.view(), name_of(door));
            record(rounds_of(rounds, door), round, measure_chain_door<Bytes>(door, name, first));
        }
    }
    bench::print("{}, a lap of {} copies", row.view(), kChainSlots);
    for (ChainDoor const door : kChainDoors) {
        DoorRounds& found = rounds_of(rounds, door);
        DoorSummary const summary = summary_of(found);
        bench::print("  {} p50={} ns p99={} ns max={} ns spread={}", name_of(door), ::fixy::Fixed<2>{summary.p50},
                     ::fixy::Fixed<2>{summary.p99}, ::fixy::Fixed<2>{summary.max}, ::fixy::Fixed<2>{summary.spread});
        bench::add_report(
            reports, found.reports.remove(middle_round_of(found.p50)).expect("each round of a door gave its report"));
    }
    bench::print("\n");
}

// The rows of the chains.
void run_chains(Blocks& blocks, RowReports& reports) {
    run_chain<24>(blocks, reports);
    run_chain<40>(blocks, reports);
    run_chain<48>(blocks, reports);
    run_chain<56>(blocks, reports);
}

// The rows of a compare or of an equality of two equal ranges of typed data.
template <Kind kind>
void run_typed_ranges(Blocks& blocks, RowReports& reports) {
    for (std::size_t const size : kTypedSizes) {
        for (OffsetPair const pair : kTypedPairs) {
            Spot const spot = spot_of(kind, size, pair);
            write_equal_ranges(blocks, spot);
            bench::RunName const row =
                bench::format_name("typed {} {} B ({},{})", name_of(kind), size, pair.target, pair.source);
            run_side_row<kind>(blocks, spot, size, row, reports);
        }
    }
}

// The rows of a compare or of an equality of two ranges that differ in one byte.
template <Kind kind>
void run_first_differences(Blocks& blocks, RowReports& reports) {
    for (std::size_t const size : kDifferenceSizes) {
        for (OffsetPair const pair : kDifferencePairs) {
            Spot const spot = spot_of(kind, size, pair);
            for (std::size_t const at :
                 ::fixy::FixedArray<std::size_t, kDifferencePlaceCount>{size / kEarlyShare, size / 2, size - 1}) {
                write_equal_ranges(blocks, spot);
                std::uint8_t const left = pattern_at(spot.source + at);
                write_byte(blocks.target(), spot.target + at, ::fixy::wrapping_narrow<std::uint8_t>(left + 0x80U));
                bench::RunName const row = bench::format_name("{} to byte {} of {} B ({},{})", name_of(kind), at, size,
                                                              pair.target, pair.source);
                run_side_row<kind>(blocks, spot, at + 1, row, reports);
            }
        }
    }
}

// The line of the distance of the two blocks of some rows.
void print_distance(::fixy::TextView rows, Blocks const& blocks) noexcept {
    bench::print("bench_memory: the target block of the {} starts {} B after its source block\n", rows,
                 blocks.distance());
}

// The rounds of the doors of a page copy.
struct PageRounds {
    DoorRounds direct{};
    DoorRounds glibc{};
    DoorRounds loop{};
};

[[nodiscard]] DoorRounds& rounds_of(PageRounds& row, PageDoor door) noexcept {
    if (door == PageDoor::Direct) return row.direct;
    if (door == PageDoor::Glibc) return row.glibc;
    return row.loop;
}

// One row of the page copies: five rounds of its doors, its line, and the report
// of the middle round of each door.  The first door of a round moves by one at
// each round.
void run_page_copy(PageBlocks& blocks, std::size_t size, std::size_t distance, Warmth warmth, RowReports& reports) {
    bench::RunName const row =
        bench::format_name("page copy {} B +{} {} {}", size, distance, name_of(warmth), name_of(blocks.pages));
    Place const place = page_place_of(blocks, size, distance);
    std::size_t const ring = warmth == Warmth::Cold ? blocks.ring : 0;
    PageRounds rounds{};
    for (std::size_t round = 0; round < kRounds; ++round) {
        for (std::size_t step = 0; step < kPageDoorCount; ++step) {
            PageDoor const door = kPageDoors.at(::fixy::Index<kPageDoorCount>::check((round + step) % kPageDoorCount)
                                                    .expect("a rest is below its divisor"));
            bench::RunName const name = bench::format_name("{} {}", row.view(), name_of(door));
            record(rounds_of(rounds, door), round, measure_page_door(door, name, place, ring));
        }
    }
    bench::print("{}", row.view());
    for (PageDoor const door : kPageDoors) {
        DoorRounds& found = rounds_of(rounds, door);
        DoorSummary const summary = summary_of(found);
        bench::print("  {} p50={} ns spread={} {} B/ns", name_of(door), ::fixy::Fixed<2>{summary.p50},
                     ::fixy::Fixed<2>{summary.spread}, ::fixy::Fixed<1>{bytes_per_ns(size, summary)});
        bench::add_report(
            reports, found.reports.remove(middle_round_of(found.p50)).expect("each round of a door gave its report"));
    }
    bench::print("\n");
}

// The rows of the page copies: each page size, count and distance, warm and
// cold, after the check of each door.
void run_page_copies(RowReports& reports) {
    for (PageSize const pages : kPageSizes) {
        PageBlocks blocks = allocate_page_blocks(pages, kRingBytes);
        print_distance(::fixy::TextView{"page copies"}, blocks.held);
        check_page_copies(blocks);
        for (std::size_t const size : kPageCopySizes) {
            for (std::size_t const distance : kDistances) {
                for (Warmth const warmth : kWarmths) {
                    run_page_copy(blocks, size, distance, warmth, reports);
                }
            }
        }
    }
}

void print_tallies(Tallies const& tallies) noexcept {
    bench::print("\nbench_memory: the verdict of each class.  A ratio is the judged door over glibc at the worst row, "
                 "and a spread is the widest share of the p50 of the judged door\n");
    std::size_t misses = 0;
    std::size_t rows = 0;
    for (Kind const kind : kKinds) {
        for (std::size_t group = 0; group < kClassCount; ++group) {
            ClassTally const tally = tallies.classes.at(tally_of_class(kind, group));
            if (tally.rows == 0) continue;
            misses += tally.misses;
            rows += tally.rows;
            bench::print(
                "class {} {}: {} rows, {} miss  p50={} p99={} max={} spread={}  {}\n", name_of(kind),
                kClassNames.at(::fixy::Index<kClassCount>::check(group).expect("a class lies below the count")),
                tally.rows, tally.misses, ::fixy::Fixed<3>{tally.worst_p50}, ::fixy::Fixed<3>{tally.worst_p99},
                ::fixy::Fixed<3>{tally.worst_max}, ::fixy::Fixed<3>{tally.widest_spread},
                tally.misses == 0 ? ::fixy::TextView{"pass"} : ::fixy::TextView{"miss"});
        }
    }
    for (MissRow const& row : tallies.misses) {
        bench::print("miss {} {} B ({},{}):{}{}{}{}\n", name_of(row.kind), row.size, row.pair.target, row.pair.source,
                     row.is_slow_at_p50 ? ::fixy::TextView{" p50"} : ::fixy::TextView{""},
                     row.is_slow_at_p99 ? ::fixy::TextView{" p99"} : ::fixy::TextView{""},
                     row.is_below_floor ? ::fixy::TextView{" floor"} : ::fixy::TextView{""},
                     row.is_floor_beaten ? ::fixy::TextView{" floor-beaten"} : ::fixy::TextView{""});
    }
    bench::print("bench_memory: {} of {} rows miss\n", misses, rows);
    if (tallies.floors_above != 0) {
        bench::print("bench_memory: warning: {} rows have a floor above the p50 of a door, so their floors are "
                     "wrong\n",
                     tallies.floors_above);
    }
}

// The argument that selects the rows of one kind.
[[nodiscard]] constexpr ::fixy::TextView argument_of(Kind kind) noexcept {
    if (kind == Kind::Copy) return ::fixy::TextView{"copy"};
    if (kind == Kind::MoveUp) return ::fixy::TextView{"move-up"};
    if (kind == Kind::MoveDown) return ::fixy::TextView{"move-down"};
    return name_of(kind);
}

// The rows of a run.
enum class Rows : std::uint8_t {
    Each,
    Check,
    OneKind,
    PageCopies,
    Chains,
};

// The selection of a run: the check alone, the rows of each kind with the page
// copies, the rows of the one kind that the argument names, the page copies, or
// the chains.
struct Selection {
    Rows rows = Rows::Each;
    ::fixy::Option<Kind> kind{};
};

[[nodiscard]] Selection selection_of(::fixy::TextView argument) noexcept {
    if (argument == ::fixy::TextView{"check"}) return Selection{.rows = Rows::Check, .kind = ::fixy::none};
    if (argument == ::fixy::TextView{"page-copy"}) return Selection{.rows = Rows::PageCopies, .kind = ::fixy::none};
    if (argument == ::fixy::TextView{"chain"}) return Selection{.rows = Rows::Chains, .kind = ::fixy::none};
    for (Kind const kind : kKinds) {
        if (argument == argument_of(kind)) return Selection{.rows = Rows::OneKind, .kind = ::fixy::some(kind)};
    }
    ::fixy::fatal(
        "bench_memory: the argument is check, copy, move-up, move-down, fill, compare, equal, page-copy or chain, "
        "or none for each kind and the page copies");
}

[[nodiscard]] Selection read_selection() noexcept {
    ::fixy::Option<::fixy::CText> const first = ::fixy::os::args().get(1);
    return first.match([](::fixy::CText const& argument) noexcept { return selection_of(argument.view()); },
                       []() noexcept { return Selection{}; });
}

[[nodiscard]] bool is_selected(Selection const& selection, Kind kind) noexcept {
    return selection.kind.match([kind](Kind chosen) noexcept { return chosen == kind; },
                                [&selection]() noexcept { return selection.rows == Rows::Each; });
}

// The names of the access patterns of the ladders, in the order of their
// enumerators.
inline constexpr ::fixy::FixedArray<::fixy::TextView, ::fixy::topology::ladder_kind_count> kLadderNames{
    "two-reads", "copy", "copy-past-caches", "fill", "fill-past-caches"};

// The line of the facts of the floors from a source: the rates of each
// ladder, and the latency, or the line that no row has a floor.
void print_floor_facts(::fixy::TextView source, FloorFacts const& facts) noexcept {
    if (!is_complete(facts)) {
        bench::print("bench_memory: {} gives no ladder of the rates of one core and no load-to-use latency, so no "
                     "row prints a floor\n",
                     source);
        return;
    }
    bench::print("bench_memory: the floor of a row comes from {}, from a set of {} B in powers of two, in bytes for "
                 "each 1000 cycles of the core at a cache point and in MB/s at a later point:",
                 source, ::fixy::topology::ladder_first_bytes);
    for (::fixy::Index<::fixy::topology::ladder_kind_count> const at :
         ::fixy::IndexRange<::fixy::topology::ladder_kind_count>{}) {
        ::fixy::topology::RateLadder const& ladder = facts.ladders.at(at);
        bench::print(" {} of {} cache points", kLadderNames.at(at), ladder.cache_points);
        for (std::size_t point = 0; point < ladder.points; ++point) {
            bench::print(" {}", ladder.raw_at(point));
        }
    }
    bench::print(" load-to-use={} cycles\n", ::fixy::Fixed<3>{static_cast<double>(facts.load_to_use_mc) / 1000.0});
}

// The points of the ladders of the test, 4 KiB to 64 MiB, and their cache
// points, 4 KiB to 16 MiB.  The clock of the test is 2000 MHz.
inline constexpr std::uint32_t kTestPoints = 15;
inline constexpr std::uint32_t kTestCachePoints = 13;
inline constexpr ::fixy::topology::Megahertz kTestClock{2000};

// The forms of the rates of a ladder of the test, in MB/s at the clock of
// the test.  Halving gives 1000 times two to the power of the points above a
// point, so each point has its own rate and the floor of a set at point i is
// a quarter of four to the power i, in ns.  PastLarge gives two times the
// halving rate from point 10 and 1000 below it.  PastFlat gives 4000 at
// each point.  A cache point holds its rate in bytes for each 1000 cycles of
// the clock of the test, the half of its rate in MB/s.
enum class TestRates : std::uint8_t {
    Halving,
    PastLarge,
    PastFlat,
};

[[nodiscard]] constexpr ::fixy::topology::RateLadder test_ladder_of(TestRates rates) noexcept {
    ::fixy::topology::RateLadder ladder{.points = kTestPoints, .cache_points = kTestCachePoints};
    for (std::size_t point = 0; point < kTestPoints; ++point) {
        std::uint32_t const halving = 1000U << (kTestPoints - 1 - point);
        std::uint32_t rate = halving;
        if (rates == TestRates::PastLarge) rate = point >= 10 ? 2 * halving : 1000;
        if (rates == TestRates::PastFlat) rate = 4000;
        if (ladder.is_cache_point(point)) {
            ladder.set_cache_rate(point, ::fixy::topology::BytesPerKilocycle{rate / (kTestClock.raw() / 1000)});
        } else {
            ladder.set_memory_rate(point, ::fixy::topology::MegabytesPerSecond{rate});
        }
    }
    return ladder;
}

// The facts of the test of the floor arithmetic: fixed ladders, in the order
// of the access patterns, and a latency of 3.6 cycles, 1.8 ns at the clock
// of the test.  They are no measure of a host.
inline constexpr FloorFacts kTestFloorFacts{
    .ladders = {test_ladder_of(TestRates::Halving), test_ladder_of(TestRates::Halving),
                test_ladder_of(TestRates::PastLarge), test_ladder_of(TestRates::Halving),
                test_ladder_of(TestRates::PastFlat)},
    .load_to_use_mc = 3600};

// One case of the test: a call at a clock, its floor on the facts of the
// test, and the working set of its point.
struct FloorCase {
    Kind kind = Kind::Copy;
    Spot spot{};
    ::fixy::topology::Megahertz clock{kTestClock};
    double ns = 0.0;
    std::uint64_t point_set = 0;
};

// The cases other than the compare at each point.  A copy at point 3 takes
// the plain rate, and at point 12 the rate past the caches, which is two
// times faster there.  A fill at point 12 takes either form at 4000 MB/s,
// and at point 14 the form past the caches.  A copy of 12 KiB has a set of
// 24 KiB, which rounds down to point 2 at 4096000 MB/s.  A move of 16 KiB
// whose target starts 8 KiB past its source has a set of 24 KiB too, and it
// moves 32 KiB at that rate.  A compare of 64 MiB has a set past the last
// point, which takes it.  A compare of 16 B takes the latency.  A fill of
// 100 B takes the first point and no latency, because it loads nothing.  At
// two times the clock, a copy at point 3, a fill at the last cache point and
// the latency take half the time, and a compare at a memory point takes the
// same time.
inline constexpr ::fixy::topology::Megahertz kDoubleClock{4000};
inline constexpr ::fixy::FixedArray<FloorCase, 13> kFloorCases{
    FloorCase{.kind = Kind::Copy, .spot = Spot{.size = 2048 << 3}, .ns = 16.0, .point_set = 4096 << 3},
    FloorCase{.kind = Kind::Copy, .spot = Spot{.size = 2048 << 12}, .ns = 2097152.0, .point_set = 4096 << 12},
    FloorCase{.kind = Kind::Fill, .spot = Spot{.size = 4096 << 12}, .ns = 4194304.0, .point_set = 4096 << 12},
    FloorCase{
        .kind = Kind::Fill, .spot = Spot{.size = std::size_t{4096} << 14}, .ns = 16777216.0, .point_set = 4096 << 14},
    FloorCase{.kind = Kind::Copy, .spot = Spot{.size = 12288}, .ns = 6.0, .point_set = 16384},
    FloorCase{
        .kind = Kind::MoveUp, .spot = Spot{.target = 8192, .source = 0, .size = 16384}, .ns = 8.0, .point_set = 16384},
    FloorCase{
        .kind = Kind::Compare, .spot = Spot{.size = std::size_t{64} << 20}, .ns = 134217728.0, .point_set = 4096 << 14},
    FloorCase{.kind = Kind::Compare, .spot = Spot{.size = 16}, .ns = 1.8, .point_set = 4096},
    FloorCase{.kind = Kind::Fill, .spot = Spot{.size = 100}, .ns = 0.006103515625, .point_set = 4096},
    FloorCase{
        .kind = Kind::Copy, .spot = Spot{.size = 2048 << 3}, .clock = kDoubleClock, .ns = 8.0, .point_set = 4096 << 3},
    FloorCase{.kind = Kind::Fill,
              .spot = Spot{.size = 4096 << 12},
              .clock = kDoubleClock,
              .ns = 2097152.0,
              .point_set = 4096 << 12},
    FloorCase{.kind = Kind::Compare,
              .spot = Spot{.size = std::size_t{64} << 20},
              .clock = kDoubleClock,
              .ns = 134217728.0,
              .point_set = 4096 << 14},
    FloorCase{.kind = Kind::Compare, .spot = Spot{.size = 16}, .clock = kDoubleClock, .ns = 0.9, .point_set = 4096}};

// The floor of one case, against its value: a floor off its value by more
// than one part in 10^12, or at another point, ends the process.  The line of
// the floor follows.
void check_floor_case(FloorCase const& test) noexcept {
    CallFloor const floor =
        floor_of_call(kTestFloorFacts, test.kind, test.spot, test.spot.size <= kPltEdge, test.clock);
    double const error = floor.ns > test.ns ? floor.ns - test.ns : test.ns - floor.ns;
    if (floor.point_set != test.point_set || !(error <= test.ns * 1e-12)) {
        ::fixy::fatal("bench_memory: the floor of a {} of {} B at {} MHz on the facts of the test is {} ns at a set of "
                      "{} B, not {} ns at a set of {} B",
                      name_of(test.kind), test.spot.size, test.clock.raw(), ::fixy::Fixed<6>{floor.ns}, floor.point_set,
                      ::fixy::Fixed<6>{test.ns}, test.point_set);
    }
    bench::print("bench_memory: the floor of a {} of {} B at {} MHz on the facts of the test is {} ns at a set of {} "
                 "B\n",
                 name_of(test.kind), test.spot.size, test.clock.raw(), ::fixy::Fixed<6>{floor.ns}, floor.point_set);
}

// The test of the floor arithmetic on the facts of the test, and the line of
// each floor, for the check: a compare at each point of the ladders, whose
// floor is a quarter of four to the power of its point in ns, and the other
// cases.
void check_floor_arithmetic() noexcept {
    print_floor_facts(::fixy::TextView{"the facts of the test"}, kTestFloorFacts);
    double quarter_power = 0.25;
    for (std::size_t point = 0; point < kTestPoints; ++point) {
        check_floor_case(FloorCase{.kind = Kind::Compare,
                                   .spot = Spot{.size = std::size_t{2048} << point},
                                   .ns = quarter_power,
                                   .point_set = ::fixy::topology::RateLadder::set_of_point(point)});
        quarter_power *= 4.0;
    }
    for (FloorCase const& test : kFloorCases) {
        check_floor_case(test);
    }
    // The line of a floor names a share above 1 of each door, and a floor at
    // or below each p50 names none.
    CallFloor const floor{.ns = 10.0, .point_set = 4096};
    DoorSummary const slower{.p50 = 10.0};
    DoorSummary const faster{.p50 = 9.0};
    bool const is_above_ours = print_floor(floor, faster, slower, slower, kTestClock);
    bench::print("\n");
    bool const is_above_glibc = print_floor(floor, slower, slower, faster, kTestClock);
    bench::print("\n");
    bool const is_above_none = print_floor(floor, slower, slower, slower, kTestClock);
    bench::print("\n");
    if (!is_above_ours || !is_above_glibc || is_above_none) {
        ::fixy::fatal("bench_memory: the line of a floor of 10 ns names a share above 1 as {}, {} and {}, not as true, "
                      "true and false",
                      is_above_ours, is_above_glibc, is_above_none);
    }
    // A door beats a floor of 10 ns past its noise, the larger of its spread
    // and its step, and a row misses.  A door within its noise gives only the
    // warning line.
    bool const is_beaten_past_step = is_floor_beaten(floor, DoorSummary{.p50 = 9.8, .step = 0.1});
    bool const is_beaten_in_step = is_floor_beaten(floor, DoorSummary{.p50 = 9.95, .step = 0.1});
    bool const is_beaten_past_spread = is_floor_beaten(floor, DoorSummary{.p50 = 9.5, .spread = 0.4, .step = 0.1});
    bool const is_beaten_in_spread = is_floor_beaten(floor, DoorSummary{.p50 = 9.7, .spread = 0.4, .step = 0.1});
    if (!is_beaten_past_step || is_beaten_in_step || !is_beaten_past_spread || is_beaten_in_spread) {
        ::fixy::fatal("bench_memory: a floor of 10 ns is beaten as {}, {}, {} and {}, not as true, false, true and "
                      "false",
                      is_beaten_past_step, is_beaten_in_step, is_beaten_past_spread, is_beaten_in_spread);
    }
    bench::print("bench_memory: a floor beaten past the noise of a door makes its row miss\n");
}

// The facts of the verdict, and their line.  The load of the host facts is a
// cold function, and a cold call on each path to the rows makes GCC compile
// the rows for size.  This function is noipa, so its calls stay out of main,
// as the calls of bench::print_system_info do.
[[gnu::noipa]] Judge load_judge() noexcept {
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    ::fixy::concurrent::HostFacts const host = ::fixy::concurrent::ParallelismRule::load_host_facts(startup);
    Judge const judge{.large_from = host.l3_bytes > 0 ? 2 * host.l3_bytes : kLargest + 1,
                      .floors = floors_of_host(),
                      .floor_facts = floor_facts_of_host()};
    bench::print("bench_memory: {} rounds of each door in each row, in ns of one call.  The L3 is {} B, so a row of "
                 "{} B or more is large.  The floors of one core in MB/s: read={} write={} copy={}, where 0 is no "
                 "measured profile.  The core runs {} cycles in a ns\n",
                 kRounds, host.l3_bytes, judge.large_from, ::fixy::Fixed<0>{judge.floors.read},
                 ::fixy::Fixed<0>{judge.floors.write}, ::fixy::Fixed<0>{judge.floors.copy},
                 ::fixy::Fixed<3>{bench::CoreClock::cycles_per_ns()});
    print_floor_facts(::fixy::TextView{"one core of the host profile"}, judge.floor_facts);
    return judge;
}

}  // namespace

int main() {
    Selection const selection = read_selection();
    bool const is_check = selection.rows == Rows::Check;
    if (selection.rows == Rows::PageCopies) {
        ::fixy::Box<RowReports> page_reports = ::fixy::mint_box<RowReports>(eff::testing::test().alloc);
        bench::print_system_info();
        run_page_copies(*page_reports);
        bench::emit_reports_json((*page_reports).view(), bench::env_json());
        return 0;
    }
    if (selection.rows == Rows::Chains) {
        Blocks chain_blocks = allocate_blocks(kTestLargest);
        ::fixy::Box<RowReports> chain_reports = ::fixy::mint_box<RowReports>(eff::testing::test().alloc);
        bench::print_system_info();
        run_chains(chain_blocks, *chain_reports);
        bench::emit_reports_json((*chain_reports).view(), bench::env_json());
        return 0;
    }

    std::size_t const checked = is_check ? kTestLargest : kCheckLargest;
    Blocks blocks = allocate_blocks(is_check ? kTestLargest : kLargest);
    print_distance(::fixy::TextView{"rows"}, blocks);
    check_doors(blocks, checked);
    bench::print("bench_memory: each door of each function gives the bytes of its definition up to {} bytes\n",
                 checked);
    if (is_check) {
        for (PageSize const pages : kPageSizes) {
            PageBlocks page_blocks = allocate_page_blocks(pages, 0);
            check_page_copies(page_blocks);
        }
        bench::print("bench_memory: each door of each page copy gives the bytes of its definition\n");
        check_chain<24>(blocks);
        check_chain<40>(blocks);
        check_chain<48>(blocks);
        check_chain<56>(blocks);
        bench::print("bench_memory: each door of each chain gives the bytes of its definition\n");
        check_floor_arithmetic();
        return 0;
    }

    bench::print_system_info();
    Judge const judge = load_judge();
    Tallies tallies{};
    ::fixy::Box<RowReports> reports = ::fixy::mint_box<RowReports>(eff::testing::test().alloc);
    if (selection.rows == Rows::Each) run_page_copies(*reports);
    if (is_selected(selection, Kind::Copy)) run_slow_copies(blocks, *reports);
    if (is_selected(selection, Kind::Copy)) run_chains(blocks, *reports);
    if (is_selected(selection, Kind::Copy)) run_rows<Kind::Copy>(blocks, judge, tallies, *reports);
    if (is_selected(selection, Kind::MoveUp)) run_rows<Kind::MoveUp>(blocks, judge, tallies, *reports);
    if (is_selected(selection, Kind::MoveDown)) run_rows<Kind::MoveDown>(blocks, judge, tallies, *reports);
    if (is_selected(selection, Kind::Fill)) run_rows<Kind::Fill>(blocks, judge, tallies, *reports);
    if (is_selected(selection, Kind::Compare)) {
        run_typed_ranges<Kind::Compare>(blocks, *reports);
        run_first_differences<Kind::Compare>(blocks, *reports);
        run_rows<Kind::Compare>(blocks, judge, tallies, *reports);
    }
    if (is_selected(selection, Kind::Equal)) {
        run_typed_ranges<Kind::Equal>(blocks, *reports);
        run_first_differences<Kind::Equal>(blocks, *reports);
        run_rows<Kind::Equal>(blocks, judge, tallies, *reports);
    }
    print_tallies(tallies);
    bench::emit_reports_json((*reports).view(), bench::env_json());
    return 0;
}
