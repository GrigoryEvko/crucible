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
//   lower address with an overlap of half the count, a fill, and a compare
//   of two equal ranges, which reads each byte.  The counts are each edge of
//   a class of foundation/os/MemoryForms.h, the edge less 1 and plus 1, then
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
// Verdict
//   A count of at most 256 bytes compares ours with glibc, each through one
//   jump of a PLT, because one jump is a large part of a short call.  A
//   larger count compares direct with glibc.  A row misses when one of these
//   holds:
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
// Check
//   Before the rows, each door of each function runs one time at each count
//   up to 1 MiB and each pair of offsets.  The bench compares the bytes of
//   the window of the call with the bytes of the definition of the function,
//   and it ends the process at the first byte that differs.
//   `bench_memory check` runs only the check, up to 64 KiB, as the test
//   bench_memory_check does.
//
// Selection
//   `bench_memory KIND` runs the check and the rows of one kind: copy,
//   move-up, move-down, fill or compare.  With no argument, the bench runs
//   the rows of each kind.
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/os/Args.h>
#include <fixy/os/HostProfile.h>
#include <foundation/AlignedBytes.h>
#include <foundation/Quarantine.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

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
};
inline constexpr std::size_t kKindCount = 5;
inline constexpr ::fixy::FixedArray<Kind, kKindCount> kKinds{Kind::Copy, Kind::MoveUp, Kind::MoveDown, Kind::Fill,
                                                             Kind::Compare};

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

// The offsets of the target and of the source of a row from a line.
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

[[nodiscard]] constexpr ::fixy::TextView name_of(Kind kind) noexcept {
    if (kind == Kind::Copy) return ::fixy::TextView{"copy"};
    if (kind == Kind::MoveUp) return ::fixy::TextView{"move up"};
    if (kind == Kind::MoveDown) return ::fixy::TextView{"move down"};
    if (kind == Kind::Fill) return ::fixy::TextView{"fill"};
    return ::fixy::TextView{"compare"};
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

// The alignment of a block.  Each block starts a page, so each row has the
// same offset in its page in each run, and the cost of a load that crosses a
// page does not change from run to run.
inline constexpr std::size_t kPageBytes = 4096;
using Block = ::foundation::AlignedBytes<kPageBytes>;

// The two blocks of the rows.  The target block holds the room of a move up,
// whose target starts half its count after its source.
struct Blocks {
    Block source;
    Block target;
};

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

[[nodiscard]] Block allocate_block(std::size_t bytes) noexcept {
    ::fixy::BlockBytes<kPageBytes> const count =
        ::fixy::BlockBytes<kPageBytes>::check(bytes).expect("a block of the bench is a count of bytes");
    return ::foundation::mint_aligned_bytes(eff::testing::test().alloc, count).fill(std::uint8_t{0});
}

void write_byte(Block& block, std::size_t position, std::uint8_t value) noexcept {
    *block.view().get(position).expect("the position is in the block") = value;
}

[[nodiscard]] std::uint8_t byte_at(Block const& block, std::size_t position) noexcept {
    return *block.view().get(position).expect("the position is in the block");
}

// The blocks of the rows up to the count largest, the source with its
// pattern.  Complexity: linear in largest.
[[nodiscard]] Blocks allocate_blocks(std::size_t largest) noexcept {
    std::size_t const rooms = 2 * kRoomBytes + kPairRoomBytes;
    Blocks blocks{allocate_block(rooms + largest), allocate_block(rooms + largest + largest / 2)};
    std::size_t const size = blocks.source.view().size();
    for (std::size_t position = 0; position < size; ++position) {
        write_byte(blocks.source, position, pattern_at(position));
    }
    return blocks;
}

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

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[memory-symbol-rows]: the rows of the base call the hidden memcpy, memmove, memset and memcmp of the program through raw addresses of the blocks, as a caller of a C library does")

}  // namespace

extern "C" {
void* bench_memory_ours_copy(void* to, void const* from, std::size_t size) noexcept;
void* bench_memory_ours_move(void* to, void const* from, std::size_t size) noexcept;
void* bench_memory_ours_fill(void* to, int value, std::size_t size) noexcept;
int bench_memory_ours_compare(void const* left, void const* right, std::size_t size) noexcept;
void* bench_memory_glibc_copy(void* to, void const* from, std::size_t size) noexcept;
void* bench_memory_glibc_move(void* to, void const* from, std::size_t size) noexcept;
void* bench_memory_glibc_fill(void* to, int value, std::size_t size) noexcept;
int bench_memory_glibc_compare(void const* left, void const* right, std::size_t size) noexcept;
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
    CRUCIBLE_PRE(spot.target + spot.size <= blocks.target.view().size());
    CRUCIBLE_PRE(spot.source + spot.size <= (is_move(kind) ? blocks.target : blocks.source).view().size());
    std::uint8_t* const target = ::foundation::core::foreign_first(blocks.target.view());
    std::uint8_t const* const source = is_move(kind) ? target : ::foundation::core::foreign_first(blocks.source.view());
    return Place{target + spot.target, source + spot.source, spot.size};
}

// The four calls of the hidden symbols of the program.
struct DirectCalls {
    [[gnu::always_inline]] static void* copy(void* to, void const* from, std::size_t size) noexcept {
        return bench_memory_symbol_copy(to, from, size);
    }
    [[gnu::always_inline]] static void* move(void* to, void const* from, std::size_t size) noexcept {
        return bench_memory_symbol_move(to, from, size);
    }
    [[gnu::always_inline]] static void* fill(void* to, int value, std::size_t size) noexcept {
        return bench_memory_symbol_fill(to, value, size);
    }
    [[gnu::always_inline]] static int compare(void const* left, void const* right, std::size_t size) noexcept {
        return bench_memory_symbol_compare(left, right, size);
    }
};

struct OursCalls {
    [[gnu::always_inline]] static void* copy(void* to, void const* from, std::size_t size) noexcept {
        return bench_memory_ours_copy(to, from, size);
    }
    [[gnu::always_inline]] static void* move(void* to, void const* from, std::size_t size) noexcept {
        return bench_memory_ours_move(to, from, size);
    }
    [[gnu::always_inline]] static void* fill(void* to, int value, std::size_t size) noexcept {
        return bench_memory_ours_fill(to, value, size);
    }
    [[gnu::always_inline]] static int compare(void const* left, void const* right, std::size_t size) noexcept {
        return bench_memory_ours_compare(left, right, size);
    }
};

struct GlibcCalls {
    [[gnu::always_inline]] static void* copy(void* to, void const* from, std::size_t size) noexcept {
        return bench_memory_glibc_copy(to, from, size);
    }
    [[gnu::always_inline]] static void* move(void* to, void const* from, std::size_t size) noexcept {
        return bench_memory_glibc_move(to, from, size);
    }
    [[gnu::always_inline]] static void* fill(void* to, int value, std::size_t size) noexcept {
        return bench_memory_glibc_fill(to, value, size);
    }
    [[gnu::always_inline]] static int compare(void const* left, void const* right, std::size_t size) noexcept {
        return bench_memory_glibc_compare(left, right, size);
    }
};

// One call of the function of kind through Calls.  The count passes through
// a barrier at each call, so the compiler can neither expand the call nor
// merge two calls of one loop.  A compare gives its order, and each other
// function gives 0.
template <class Calls, Kind kind>
[[gnu::always_inline]] inline int call_once(Place const& place) noexcept {
    std::size_t size = place.size;
    bench::do_not_optimize(size);
    if constexpr (kind == Kind::Copy) {
        bench::do_not_optimize(Calls::copy(place.to, place.from, size));
        return 0;
    } else if constexpr (kind == Kind::Fill) {
        bench::do_not_optimize(Calls::fill(place.to, int{kFillByte}, size));
        return 0;
    } else if constexpr (kind == Kind::Compare) {
        int const order = Calls::compare(place.from, place.to, size);
        bench::do_not_optimize(order);
        return order;
    } else {
        bench::do_not_optimize(Calls::move(place.to, place.from, size));
        return 0;
    }
}

template <class Calls, Kind kind>
[[nodiscard]] bench::Report measure_place(Place const place, Sampling const sampling) {
    bench::Run run{::fixy::TextView{"memory"}};
    for (::fixy::CpuIndex const core : bench::env_core())
        static_cast<void>(run.core(core));
    static_cast<void>(
        run.samples(sampling.samples).warmup(sampling.warmup).batch(sampling.batch).max_wall_ms(kRowWallMs));
    return run.measure([place]() noexcept { static_cast<void>(call_once<Calls, kind>(place)); });
}

// The report of one door of one row.
template <Kind kind>
[[nodiscard]] bench::Report measure_door(Door door, Blocks& blocks, Spot spot) {
    Place const place = place_of<kind>(blocks, spot);
    Sampling const sampling = sampling_of(spot.size);
    if (door == Door::Direct) return measure_place<DirectCalls, kind>(place, sampling);
    if (door == Door::Ours) return measure_place<OursCalls, kind>(place, sampling);
    return measure_place<GlibcCalls, kind>(place, sampling);
}

// One call of one door of one row, for the check.
template <Kind kind>
[[nodiscard]] int run_door_once(Door door, Blocks& blocks, Spot spot) noexcept {
    Place const place = place_of<kind>(blocks, spot);
    if (door == Door::Direct) return call_once<DirectCalls, kind>(place);
    if (door == Door::Ours) return call_once<OursCalls, kind>(place);
    return call_once<GlibcCalls, kind>(place);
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

// The check of a compare: two equal ranges give 0, then a range that differs
// at its first and at its last byte gives the sign of the left byte less the
// right byte.
void check_compare(Blocks& blocks, Door door, Spot spot) noexcept {
    for (std::size_t const position : ::fixy::FixedArray<std::size_t, 2>{0, spot.size - 1}) {
        for (std::size_t index = 0; index < spot.size; ++index) {
            write_byte(blocks.target, spot.target + index, pattern_at(spot.source + index));
        }
        int const equal = run_door_once<Kind::Compare>(door, blocks, spot);
        if (equal != 0) {
            ::fixy::fatal("bench_memory: the {} compare of two equal ranges of {} bytes gave {}", name_of(door),
                          spot.size, equal);
        }
        std::uint8_t const left = pattern_at(spot.source + position);
        std::uint8_t const right = ::fixy::wrapping_narrow<std::uint8_t>(left + 0x80U);
        write_byte(blocks.target, spot.target + position, right);
        int const expected = left < right ? -1 : 1;
        int const order = run_door_once<Kind::Compare>(door, blocks, spot);
        if (sign_of(order) != expected) {
            ::fixy::fatal("bench_memory: the {} compare of {} bytes that differ at byte {} gave {}, not the sign {}",
                          name_of(door), spot.size, position, order, expected);
        }
    }
}

// One call of one door at one spot, and the compare of each byte of its
// window with the definition.  Complexity: linear in the count.
template <Kind kind>
void check_spot(Blocks& blocks, Door door, Spot spot) noexcept {
    Window const window = window_of(kind, spot);
    for (std::size_t position = window.first; position < window.end; ++position) {
        write_byte(blocks.target, position, target_pattern_at(position));
    }
    if constexpr (kind == Kind::Compare) {
        check_compare(blocks, door, spot);
    } else {
        static_cast<void>(run_door_once<kind>(door, blocks, spot));
        for (std::size_t position = window.first; position < window.end; ++position) {
            std::uint8_t const written = byte_at(blocks.target, position);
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
}

// The p50 and the p99 of each round of one door of a row, and its largest
// time.
struct DoorRounds {
    ::fixy::FixedArray<double, kRounds> p50{};
    ::fixy::FixedArray<double, kRounds> p99{};
    double max = 0.0;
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

void record(DoorRounds& rounds, std::size_t round, bench::Percentiles const& times) noexcept {
    rounds.p50.set(round_at(round), times.p50);
    rounds.p99.set(round_at(round), times.p99);
    if (times.max > rounds.max) rounds.max = times.max;
}

[[nodiscard]] bench::Percentiles percentiles_of(::fixy::FixedArray<double, kRounds> const& values) noexcept {
    ::fixy::HeapArray<double> samples = ::fixy::mint_heap_array_with<double>(
        eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<kRounds>(),
        [&values](std::size_t index) noexcept { return values.at(round_at(index)); });
    return bench::Percentiles::compute(samples);
}

// The summary of the rounds of one door (the head comment).
struct DoorSummary {
    double p50 = 0.0;
    double p99 = 0.0;
    double max = 0.0;
    double spread = 0.0;
};

[[nodiscard]] DoorSummary summary_of(DoorRounds const& rounds) noexcept {
    bench::Percentiles const p50 = percentiles_of(rounds.p50);
    bench::Percentiles const p99 = percentiles_of(rounds.p99);
    if (!(p50.min > 0.0)) ::fixy::fatal("bench_memory: a round of a door gave no time");
    return DoorSummary{p50.p50, p99.p50, rounds.max, p50.max - p50.min};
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
    if (kind == Kind::Compare) return floors.read;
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

// The facts of the verdict: the smallest count of a large row, and the
// floors of one core.
struct Judge {
    std::size_t large_from = 0;
    Floors floors{};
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
};

inline constexpr std::size_t kRowCount = kKindCount * kSizeCount * kPairCount;

struct Tallies {
    ::fixy::FixedArray<ClassTally, kKindCount * kClassCount> classes{};
    ::fixy::FixedList<MissRow, kRowCount> misses{};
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

void print_door(::fixy::TextView name, DoorSummary const& summary) noexcept {
    bench::print("  {} p50={} p99={} max={} spread={}", name, ::fixy::Fixed<2>{summary.p50},
                 ::fixy::Fixed<2>{summary.p99}, ::fixy::Fixed<2>{summary.max}, ::fixy::Fixed<2>{summary.spread});
}

// The verdict of one row, its line, and its part of the tallies.
void judge_row(Kind kind, Spot spot, OffsetPair pair, RowRounds const& rounds, Judge const& judge,
               Tallies& tallies) noexcept {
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
    print_door(::fixy::TextView{"direct"}, direct);
    print_door(::fixy::TextView{"ours"}, ours);
    print_door(::fixy::TextView{"glibc"}, glibc);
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
    bool const is_miss = row.is_slow_at_p50 || row.is_slow_at_p99 || row.is_below_floor;
    bench::print("  {}\n", is_miss ? ::fixy::TextView{"miss"} : ::fixy::TextView{"pass"});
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

// The rows of one function: each count, each pair of offsets, five rounds
// of each door.  A compare row first writes the bytes of its source range
// into its target range.
template <Kind kind>
void run_rows(Blocks& blocks, Judge const& judge, Tallies& tallies) {
    for (std::size_t const size : kSizes) {
        for (OffsetPair const pair : kPairs) {
            Spot const spot = spot_of(kind, size, pair);
            if constexpr (kind == Kind::Compare) {
                for (std::size_t index = 0; index < spot.size; ++index) {
                    write_byte(blocks.target, spot.target + index, pattern_at(spot.source + index));
                }
            }
            RowRounds rounds{};
            for (std::size_t round = 0; round < kRounds; ++round) {
                for (std::size_t step = 0; step < kDoorCount; ++step) {
                    Door const door = kDoors.at(door_at((round + step) % kDoorCount));
                    bench::Report const report = measure_door<kind>(door, blocks, spot);
                    record(rounds_of(rounds, door), round, report.pct);
                }
            }
            judge_row(kind, spot, pair, rounds, judge, tallies);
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
        bench::print("miss {} {} B ({},{}):{}{}{}\n", name_of(row.kind), row.size, row.pair.target, row.pair.source,
                     row.is_slow_at_p50 ? ::fixy::TextView{" p50"} : ::fixy::TextView{""},
                     row.is_slow_at_p99 ? ::fixy::TextView{" p99"} : ::fixy::TextView{""},
                     row.is_below_floor ? ::fixy::TextView{" floor"} : ::fixy::TextView{""});
    }
    bench::print("bench_memory: {} of {} rows miss\n", misses, rows);
}

// The argument that selects the rows of one kind.
[[nodiscard]] constexpr ::fixy::TextView argument_of(Kind kind) noexcept {
    if (kind == Kind::Copy) return ::fixy::TextView{"copy"};
    if (kind == Kind::MoveUp) return ::fixy::TextView{"move-up"};
    if (kind == Kind::MoveDown) return ::fixy::TextView{"move-down"};
    if (kind == Kind::Fill) return ::fixy::TextView{"fill"};
    return ::fixy::TextView{"compare"};
}

// The selection of a run: the check alone, or the rows of each kind, or of
// the one kind that the argument names.
struct Selection {
    bool is_check = false;
    ::fixy::Option<Kind> kind{};
};

[[nodiscard]] Selection selection_of(::fixy::TextView argument) noexcept {
    if (argument == ::fixy::TextView{"check"}) return Selection{.is_check = true, .kind = ::fixy::none};
    for (Kind const kind : kKinds) {
        if (argument == argument_of(kind)) return Selection{.is_check = false, .kind = ::fixy::some(kind)};
    }
    ::fixy::fatal("bench_memory: the argument is check, copy, move-up, move-down, fill or compare, or none for each "
                  "kind");
}

[[nodiscard]] Selection read_selection() noexcept {
    ::fixy::Option<::fixy::CText> const first = ::fixy::os::args().get(1);
    return first.match([](::fixy::CText const& argument) noexcept { return selection_of(argument.view()); },
                       []() noexcept { return Selection{}; });
}

[[nodiscard]] bool is_selected(Selection const& selection, Kind kind) noexcept {
    return selection.kind.match([kind](Kind chosen) noexcept { return chosen == kind; },
                                []() noexcept { return true; });
}

// The facts of the verdict, and their line.  The load of the host facts is a
// cold function, and a cold call on each path to the rows makes GCC compile
// the rows for size.  This function is noipa, so its calls stay out of main,
// as the calls of bench::print_system_info do.
[[gnu::noipa]] Judge load_judge() noexcept {
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    ::fixy::concurrent::HostFacts const host = ::fixy::concurrent::ParallelismRule::load_host_facts(startup);
    Judge const judge{.large_from = host.l3_bytes > 0 ? 2 * host.l3_bytes : kLargest + 1, .floors = floors_of_host()};
    bench::print("bench_memory: {} rounds of each door in each row, in ns of one call.  The L3 is {} B, so a row of "
                 "{} B or more is large.  The floors of one core in MB/s: read={} write={} copy={}, where 0 is no "
                 "measured profile\n",
                 kRounds, host.l3_bytes, judge.large_from, ::fixy::Fixed<0>{judge.floors.read},
                 ::fixy::Fixed<0>{judge.floors.write}, ::fixy::Fixed<0>{judge.floors.copy});
    return judge;
}

}  // namespace

int main() {
    Selection const selection = read_selection();
    std::size_t const checked = selection.is_check ? kTestLargest : kCheckLargest;
    Blocks blocks = allocate_blocks(selection.is_check ? kTestLargest : kLargest);
    check_doors(blocks, checked);
    bench::print("bench_memory: each door of each function gives the bytes of its definition up to {} bytes\n",
                 checked);
    if (selection.is_check) return 0;

    bench::print_system_info();
    Judge const judge = load_judge();
    Tallies tallies{};
    if (is_selected(selection, Kind::Copy)) run_rows<Kind::Copy>(blocks, judge, tallies);
    if (is_selected(selection, Kind::MoveUp)) run_rows<Kind::MoveUp>(blocks, judge, tallies);
    if (is_selected(selection, Kind::MoveDown)) run_rows<Kind::MoveDown>(blocks, judge, tallies);
    if (is_selected(selection, Kind::Fill)) run_rows<Kind::Fill>(blocks, judge, tallies);
    if (is_selected(selection, Kind::Compare)) run_rows<Kind::Compare>(blocks, judge, tallies);
    print_tallies(tallies);
    return 0;
}
