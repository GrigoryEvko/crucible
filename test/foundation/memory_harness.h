#pragma once

// The differential harness of the memory forms of foundation/core/MemoryForms.h.
//
// Each phase compares one form with a loop of one byte, over the sizes, the
// alignments and the distances of a scope:
//
//   copy     two ranges apart, at each pair of alignments of the two starts
//            for a short size, and at a set of pairs and five distances of
//            the two ranges in the page for a long one.  A size past eight
//            chunks runs with a stream threshold of 0, of 2048 and of the
//            largest count, so the stores past the caches and the plain
//            stores each run.  Four sizes about one and two pages run at each
//            distance in the page
//   move     two ranges of one block at each distance in each direction,
//            from one start to one byte past the end of the range
//   fill     each alignment of the target at the start and at the end of a
//            page, with three values
//   compare  each pair of alignments, for a size of at most 64 bytes also at
//            the end of a page: two equal ranges, one byte that differs at a
//            set of positions, and a second one after it.  The form gives the
//            exact difference of the first two bytes that differ
//   fence    each range starts at the first byte after a page with no access
//            or ends at the last byte before one, so an access of one byte
//            outside a range ends the process in each build
//   doors    the typed doors of foundation/os/MemoryLevel.h: a copy, a fill
//            and a compare over Views, a refusal of two counts, and a run of
//            stores of lines past the caches (PastCacheStores)
//
// The phases run on the forms of the level (LevelForms), on the copies of two
// ranges apart and the fills past the caches (ApartForms), on the typed
// entries of foundation/core/MemoryRuns.h (EntryForms) and on the C symbols
// (SymbolForms).  The phase doors of ApartForms checks the copy and the equal
// compare of each constant count, a copy_run and a fill_run of each count that
// GCC knows, each count of the shapes of a short run, the overlaps that the copy
// that loads ahead permits, and the fill of words of 2, 4 and 8 bytes.
//
// Each check reads each byte of the target and kGuard bytes on each side of
// it.  Under AddressSanitizer the guards of each range are poisoned, so a
// form that reads one byte outside a range ends the process too.
//
// The functions that hold a byte loop of the harness have no check of
// ThreadSanitizer (gnu::no_sanitize_thread).  The harness has one thread, so
// no such loop can race, and the check of each of its bytes makes the copy
// phase run 14 times the instructions.  A form is a call out of such a
// function, and GCC does not inline a function with the check into one with
// no check, so each access of a form keeps its check.
//
// The scope split is the scope of each run of the suite, and the scope whole
// is the scope of the nightly.  A failure ends the process with the form, the
// size, the two offsets and the position of the byte.
//
// Each name is in an unnamed namespace, so each unit that includes the header
// keeps its own body of the harness.

#include <foundation/AlignedBytes.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Array.h>
#include <foundation/core/Convert.h>
#include <foundation/core/MemoryForms.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/GuardedRegion.h>
#include <foundation/os/MemoryLevel.h>
#include <foundation/os/Poison.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace memory_harness {

namespace forms = ::foundation::os::detail;

// The phases of the harness.  The phase places runs the compares at each distance of
// the two ranges in a line.
enum class MemoryPhase : std::uint8_t {
    copy,
    move,
    fill,
    compare,
    places,
    searches,
    fence,
    doors,
};

// The scope of a run: the split of each run of the suite, or the whole set of
// sizes and distances of the nightly.
enum class MemoryScope : std::uint8_t {
    split,
    whole,
};

// The bounds of a scope.  A short size is a size to pairs_to, compares_to or
// moves_to.  A long size is a size after it to kLongest: each one when
// has_each_long_size holds, or else the sizes next to each multiple of 32.
struct Bounds {
    std::size_t pairs_to = 0;
    std::size_t compares_to = 0;
    std::size_t moves_to = 0;
    bool has_each_long_size = false;
};

// The short sizes of the compares in the scope split.  Under ThreadSanitizer the
// forms take the arms that they take under AddressSanitizer (memory_profile_of of
// foundation/core/MemoryForms.h), and the harness has one thread.  So that build
// repeats the default one at many times its cost, and it takes fewer sizes.
#if defined(__SANITIZE_THREAD__)
inline constexpr std::size_t kSplitCompares = 136;
#else
inline constexpr std::size_t kSplitCompares = 520;
#endif

[[nodiscard]] constexpr Bounds bounds_of(MemoryScope scope) noexcept {
    return scope == MemoryScope::whole
             ? Bounds{.pairs_to = 1100, .compares_to = 1100, .moves_to = 600, .has_each_long_size = true}
             : Bounds{.pairs_to = 520, .compares_to = kSplitCompares, .moves_to = 300, .has_each_long_size = false};
}

// The bytes of a chunk of the forms of the level of the unit.
inline constexpr std::size_t kChunkBytes = forms::kMemoryChunkBytes;

inline constexpr std::size_t kLongest = 4224;
inline constexpr std::size_t kGuard = 64;
inline constexpr std::size_t kPage = 4096;
inline constexpr std::size_t kAlignments = 64;
inline constexpr unsigned char kGuardByte = 0xA5;

// A stream threshold that no size reaches.
inline constexpr std::size_t kNoStream = ~std::size_t{0};

// The alignments of a long size, and the distances of the target past the
// source in the page of 4096 bytes.  A copy takes another way at 0 and at eight
// chunks (way_of_copy_ of foundation/core/MemoryForms.h).  So the distances hold
// 0 and eight chunks of 16, 32 and 64 bytes, and the alignments move each of
// them one byte below.
inline constexpr ::foundation::core::FixedArray<std::size_t, 6> kLongOffsets{0, 1, 15, 31, 32, 63};
inline constexpr ::foundation::core::FixedArray<std::size_t, 5> kPageDistances{0, 128, 256, 512, 3000};

// The sizes of a compare that run at each distance of the two ranges in a line,
// and the places of the left range.  A long equality takes another permute at a
// distance of a multiple of 4, at another even one and at an odd one
// (unequal_aligned_ of foundation/core/MemoryForms.h).  So the sizes stand on
// both sides of its first count, beside a count with one turn more or less, and at
// the longest one.
inline constexpr ::foundation::core::FixedArray<std::size_t, 8> kEachPlaceSizes{1023, 1024, 1025, 1088,
                                                                                1343, 1344, 2048, kLongest};
inline constexpr ::foundation::core::FixedArray<std::size_t, 4> kEachPlaceOffsets{0, 1, 20, 63};
// The distance of two positions of a difference, which has no factor in common with a
// line, and the bytes at the end whose positions all hold one: four units of 32 bytes
// and the two bytes before them.
inline constexpr std::size_t kPlaceStep = 61;
inline constexpr std::size_t kRestBytes = 130;

// The sizes that run at each distance in the page: on both sides of a page,
// where the ways of a copy change, one with a rest, and two pages.
inline constexpr ::foundation::core::FixedArray<std::size_t, 4> kEachDistanceSizes{kPage - 1, kPage, 5000, 2 * kPage};

// The first bytes of a range, before its alignment: beside the start of a
// page, and in the last 64 bytes of a page.  A masked store and a masked load
// of AVX-512BW take another path for a range that starts there.
inline constexpr ::foundation::core::FixedArray<std::size_t, 2> kPagePlaces{kGuard, kPage - 64};

// The bytes of a block of the harness: the longest range at the largest
// distance, its alignment and its guards, up to a multiple of a page.
inline constexpr std::size_t kBlockBytes = 4 * kPage;
inline constexpr std::size_t kMoveBlockBytes = 8 * kPage;

[[nodiscard]] constexpr bool is_long_size_of(std::size_t size, Bounds const& bounds) noexcept {
    std::size_t const rest = size % 32;
    return bounds.has_each_long_size || rest <= 1 || rest == 31;
}

// The byte of the pattern at a position.  The three terms move the pattern
// from one block of 128 bytes to the next, so a block that lands at another
// place gives another byte.
[[nodiscard, gnu::no_sanitize_thread]] constexpr unsigned char pattern_at(std::size_t position) noexcept {
    std::size_t const mixed = position ^ (position >> 7) ^ (position >> 13);
    return static_cast<unsigned char>((mixed * 167U + 59U) & 0xFFU);
}

// Ends the process with a check that failed.
[[noreturn, gnu::cold, gnu::noinline]] void refuse(::foundation::core::TextView check, std::size_t size,
                                                   std::size_t first, std::size_t second, std::size_t at) noexcept {
    ::foundation::core::fatal("the memory harness at chunks of {} bytes: the {} of {} bytes at the offsets {} and {} "
                              "is wrong at the byte {}",
                              kChunkBytes, check, size, first, second, at);
}

// The doors phase.

using DoorBlock = ::foundation::AlignedBytes<kPage>;
using DoorBytes = ::foundation::core::View<std::uint8_t>;
using DoorSource = ::foundation::core::View<std::uint8_t const>;

// The offsets of the two windows of a door for a short size.
inline constexpr ::foundation::core::FixedArray<std::size_t, 10> kDoorOffsets{0, 1, 3, 7, 8, 15, 16, 31, 32, 63};

[[nodiscard]] DoorBlock mint_door_block() noexcept {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    return ::foundation::mint_aligned_bytes(alloc, ::foundation::alloc::BlockBytes<kPage>::constant<2 * kPage>())
        .fill(kGuardByte);
}

// Writes the pattern of the positions from first to each byte.
void write_pattern(DoorBytes bytes, std::size_t first) noexcept {
    std::size_t position = first;
    for (std::uint8_t& byte : bytes) {
        byte = pattern_at(position);
        ++position;
    }
}

[[nodiscard]] std::uint8_t byte_at(DoorBlock const& block, std::size_t position) noexcept {
    return *block.view().get(position).expect("the position is in the block");
}

// A fill, a copy and a compare of two windows of one count through the doors
// over Views, against a loop of one byte.  The compare also gives the exact
// difference of one byte that differs.  The byte on each side of the target
// keeps its value.
void check_door_windows(DoorBlock& target, DoorBlock const& source, std::size_t size, std::size_t to_first,
                        std::size_t from_first) noexcept {
    namespace os = ::foundation::os;
    DoorBytes const to = target.view().window(to_first, size).expect("the window is in the block");
    DoorSource const from = source.view().window(from_first, size).expect("the window is in the block");
    os::fill_bytes_of_level(to, 0x5A);
    for (std::uint8_t const byte : to) {
        if (byte != 0x5A) refuse("fill of a view", size, to_first, from_first, 0);
    }
    if (os::copy_bytes_of_level(to, from).is_err()) refuse("copy of a view", size, to_first, from_first, 0);
    std::size_t position = from_first;
    for (std::uint8_t const byte : to) {
        if (byte != pattern_at(position)) refuse("copy of a view", size, to_first, from_first, position - from_first);
        ++position;
    }
    if (os::compare_bytes_of_level(to, from).expect("the two views have one count") != 0) {
        refuse("compare of two views", size, to_first, from_first, size);
    }
    if (size > 0) {
        std::uint8_t& changed = *to.get(size / 2).expect("the middle is in the window");
        int const kept = changed;
        changed = static_cast<std::uint8_t>(changed ^ 0x80U);
        if (os::compare_bytes_of_level(to, from).expect("the two views have one count") != int{changed} - kept) {
            refuse("compare of two views", size, to_first, from_first, size / 2);
        }
    }
    if (byte_at(target, to_first - 1) != kGuardByte || byte_at(target, to_first + size) != kGuardByte) {
        refuse("guard of a view", size, to_first, from_first, 0);
    }
    os::fill_bytes_of_level(to, kGuardByte);
}

// A copy of two windows of one block that overlap, or that lie a shift
// apart, through the door over Views.
void check_door_move(DoorBlock& block, std::size_t size, std::size_t to_first, std::size_t from_first) noexcept {
    std::size_t const low = to_first < from_first ? to_first : from_first;
    std::size_t const high = (to_first < from_first ? from_first : to_first) + size;
    write_pattern(block.view().window(low - 1, high - low + 2).expect("the range is in the block"), low - 1);
    DoorBytes const to = block.view().window(to_first, size).expect("the window is in the block");
    DoorSource const from = block.view().window(from_first, size).expect("the window is in the block");
    if (::foundation::os::copy_bytes_of_level(to, from).is_err())
        refuse("move of a view", size, to_first, from_first, 0);
    for (std::size_t at = low - 1; at <= high; ++at) {
        bool const is_target = at >= to_first && at < to_first + size;
        if (byte_at(block, at) != pattern_at(is_target ? from_first + (at - to_first) : at)) {
            refuse("move of a view", size, to_first, from_first, at);
        }
    }
}

// Two Views of two counts give LengthMismatch, and the copy then writes
// nothing.
void check_door_mismatch(DoorBlock& target, DoorBlock const& source) noexcept {
    DoorBytes const to = target.view().window(kGuard, 100).expect("the window is in the block");
    DoorSource const from = source.view().window(kGuard, 101).expect("the window is in the block");
    bool const is_refused = ::foundation::os::copy_bytes_of_level(to, from).is_err()
                         && ::foundation::os::compare_bytes_of_level(to, from).is_err();
    bool is_kept = true;
    for (std::uint8_t const byte : to) {
        is_kept = is_kept && byte == kGuardByte;
    }
    if (!is_refused || !is_kept) refuse("pair of views of two counts", 100, 0, 0, 0);
}

// The doors over Views at each size of the split scope: each pair of
// kDoorOffsets for a short size and of kLongOffsets for a long one, and each
// move of a size to 300 by up to 72 bytes.
[[nodiscard]] std::uint64_t check_view_doors() noexcept {
    constexpr Bounds bounds = bounds_of(MemoryScope::split);
    DoorBlock source = mint_door_block();
    write_pattern(source.view(), 0);
    DoorBlock target = mint_door_block();
    std::uint64_t checks = 1;
    check_door_mismatch(target, source);
    auto const check_pairs = [&target, &source, &checks](std::size_t size, auto const& offsets) noexcept {
        for (std::size_t const to_offset : offsets) {
            for (std::size_t const from_offset : offsets) {
                check_door_windows(target, source, size, kGuard + to_offset, kGuard + from_offset);
                ++checks;
            }
        }
    };
    for (std::size_t size = 0; size <= kPage; ++size) {
        if (size <= bounds.pairs_to) {
            check_pairs(size, kDoorOffsets);
        } else if (is_long_size_of(size, bounds)) {
            check_pairs(size, kLongOffsets);
        }
    }
    constexpr std::size_t base = kGuard + 32;
    for (std::size_t size = 0; size <= bounds.moves_to; ++size) {
        for (std::size_t shift = 0; shift <= 72; ++shift) {
            check_door_move(target, size, base + shift, base);
            check_door_move(target, size, base, base + shift);
            checks += 2;
        }
    }
    return checks;
}

// A run of PastCacheStores writes a word of its own to each line of an array,
// and a second run copies those lines to a second array.  After the end of
// each run, each word of each line holds its value, and the source of the
// copy keeps its words.
[[nodiscard]] std::uint64_t run_lines() noexcept {
    using ::foundation::os::MemoryLine;
    using ::foundation::os::PastCacheStores;
    constexpr std::size_t line_count = 1024;
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::HeapArray<MemoryLine> source = ::foundation::core::mint_heap_array(
        alloc, ::foundation::core::HeapCount<MemoryLine>::constant<line_count>(), MemoryLine{});
    source = ::foundation::core::with_mut(std::move(source), [](auto run) noexcept {
        PastCacheStores stores{};
        std::uint64_t word = 1;
        for (MemoryLine& line : run) {
            stores.store(line, MemoryLine{word});
            ++word;
        }
    });
    ::foundation::core::HeapArray<MemoryLine> target = ::foundation::core::mint_heap_array(
        alloc, ::foundation::core::HeapCount<MemoryLine>::of(source), MemoryLine{0xFFFFFFFFFFFFFFFFULL});
    target = ::foundation::core::with_mut(std::move(target), [&source](auto run) noexcept {
        PastCacheStores stores{};
        auto read = source.view().begin();
        for (MemoryLine& line : run) {
            stores.store(line, *read);
            ++read;
        }
    });
    std::uint64_t expected = 1;
    auto copied = target.view().begin();
    for (MemoryLine const& line : source.view()) {
        for (std::uint64_t const word : line.words()) {
            if (word != expected) refuse("line that a copy reads", sizeof(MemoryLine), expected, word, 0);
        }
        for (std::uint64_t const word : (*copied).words()) {
            if (word != expected) refuse("copy of a line", sizeof(MemoryLine), expected, word, 0);
        }
        ++copied;
        ++expected;
    }
    return line_count;
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[memory-forms-harness]: the forms take raw addresses, and the harness poisons the guards beside each range and puts ranges beside a page with no access.  The base has no View of writable bytes over mapped pages, so the region can go when it has one")

// The starts of the two runs of a call of a form: the target and the source of a
// copy or a move, or the left and the right run of a compare.
struct Runs final {
    unsigned char* target = nullptr;
    unsigned char const* source = nullptr;
};

// The forms of the level of the unit.  Only the phases read takes_threshold,
// and the property program runs no phase.
struct LevelForms {
    static void copy(Runs runs, std::size_t size, std::size_t stream) noexcept {
        forms::copy_bytes_(runs.target, runs.source, size, stream);
    }
    static void move(Runs runs, std::size_t size) noexcept {
        forms::copy_bytes_(runs.target, runs.source, size, kNoStream);
    }
    static void fill(unsigned char* target, unsigned char value, std::size_t size) noexcept {
        forms::fill_bytes_(target, value, size);
    }
    [[nodiscard]] static int compare(Runs runs, std::size_t size) noexcept {
        return forms::compare_bytes_(runs.target, runs.source, size);
    }
    [[nodiscard]] static bool is_equal(Runs runs, std::size_t size) noexcept {
        return forms::unequal_bytes_(runs.target, runs.source, size) == 0;
    }
    [[nodiscard]] static std::size_t find_byte(unsigned char const* text, std::size_t size,
                                               unsigned char byte) noexcept {
        return forms::find_byte_(text, size, byte);
    }
    [[nodiscard]] static std::size_t find_bytes(unsigned char const* text, std::size_t size,
                                                unsigned char const* needle, std::size_t needle_size) noexcept {
        return forms::find_bytes_(text, size, needle, needle_size);
    }
    [[maybe_unused]] static constexpr bool takes_threshold = true;
    [[maybe_unused]] static constexpr std::size_t first_copy = 0;
};

// The copies of two ranges apart and the fills past the caches, at the level
// of the unit.  The largest threshold stands for the stores through the
// caches, the threshold 0 for the stores past them, and each other one for the
// start fact.  A copy of at most eight chunks has the classes of LevelForms, so
// the copy phase starts after them.  The move and the compare are those of
// LevelForms.
struct ApartForms final : LevelForms {
    static void copy(Runs runs, std::size_t size, std::size_t stream) noexcept {
        using ::foundation::os::StoreClass;
        if (stream == kNoStream) {
            forms::copy_apart_bytes_<StoreClass::through_caches>(runs.target, runs.source, size);
        } else if (stream == 0) {
            forms::copy_apart_bytes_<StoreClass::past_caches>(runs.target, runs.source, size);
        } else {
            forms::copy_apart_bytes_<StoreClass::by_start_fact>(runs.target, runs.source, size, stream);
        }
    }
    static void fill(unsigned char* target, unsigned char value, std::size_t size) noexcept {
        forms::fill_bytes_<::foundation::os::StoreClass::past_caches>(target, value, size);
    }
    [[maybe_unused]] static constexpr std::size_t first_copy = 8 * kChunkBytes + 1;
};

// The typed entries of foundation/core/MemoryRuns.h, whose bodies run the
// forms of the level of the build.  A threshold picks the class of the stores
// as for ApartForms, and the start fact of the process stands for each one that
// is neither 0 nor the largest.  A fill of 0x5A stores past the caches.
struct EntryForms final {
    static void copy(Runs runs, std::size_t size, std::size_t stream) noexcept {
        using ::foundation::os::RunRelation;
        using ::foundation::os::StoreClass;
        if (stream == kNoStream) {
            ::foundation::os::copy_run<RunRelation::apart, StoreClass::through_caches>(runs.target, runs.source, size);
        } else if (stream == 0) {
            ::foundation::os::copy_run<RunRelation::apart, StoreClass::past_caches>(runs.target, runs.source, size);
        } else {
            ::foundation::os::copy_run<RunRelation::apart>(runs.target, runs.source, size);
        }
    }
    static void move(Runs runs, std::size_t size) noexcept {
        ::foundation::os::copy_run<::foundation::os::RunRelation::may_overlap>(runs.target, runs.source, size);
    }
    static void fill(unsigned char* target, unsigned char value, std::size_t size) noexcept {
        if (value == 0x5A) {
            ::foundation::os::fill_run<::foundation::os::StoreClass::past_caches>(target, value, size);
        } else {
            ::foundation::os::fill_run(target, value, size);
        }
    }
    [[nodiscard]] static int compare(Runs runs, std::size_t size) noexcept {
        return ::foundation::os::compare_run<unsigned char>(runs.target, runs.source, size);
    }
    [[nodiscard]] static bool is_equal(Runs runs, std::size_t size) noexcept {
        return ::foundation::os::equal_run<unsigned char>(runs.target, runs.source, size);
    }
    [[nodiscard]] static std::size_t find_byte(unsigned char const* text, std::size_t size,
                                               unsigned char byte) noexcept {
        return forms::find_byte_out_(text, size, byte);
    }
    [[nodiscard]] static std::size_t find_bytes(unsigned char const* text, std::size_t size,
                                                unsigned char const* needle, std::size_t needle_size) noexcept {
        return forms::find_bytes_out_(text, size, needle, needle_size);
    }
    [[maybe_unused]] static constexpr bool takes_threshold = true;
    [[maybe_unused]] static constexpr std::size_t first_copy = 0;
};

// The C symbols of the program, through calls that the optimizer cannot read
// (src/foundation/os/Memory.cpp).  They read the stream threshold of the
// start fact, so the harness gives them no other one.
struct SymbolForms final {
    [[gnu::noipa]] static void copy(Runs runs, std::size_t size, std::size_t) noexcept {
        __builtin_memcpy(runs.target, runs.source, size);
    }
    [[gnu::noipa]] static void move(Runs runs, std::size_t size) noexcept {
        __builtin_memmove(runs.target, runs.source, size);
    }
    [[gnu::noipa]] static void fill(unsigned char* target, unsigned char value, std::size_t size) noexcept {
        __builtin_memset(target, value, size);
    }
    [[nodiscard, gnu::noipa]] static int compare(Runs runs, std::size_t size) noexcept {
        return __builtin_memcmp(runs.target, runs.source, size);
    }
    // The equality has no C symbol, so the symbol of the compare stands for it.
    [[nodiscard]] static bool is_equal(Runs runs, std::size_t size) noexcept { return compare(runs, size) == 0; }
    [[maybe_unused]] static constexpr bool takes_threshold = false;
    [[maybe_unused]] static constexpr std::size_t first_copy = 0;
};

// The blocks of the harness, each at the start of a page.
struct Blocks final {
    unsigned char* first = nullptr;
    unsigned char* second = nullptr;
    unsigned char* moving = nullptr;
};

// The guards of a range: the value kGuardByte in kGuard bytes on each side.
[[gnu::no_sanitize_thread]] void set_guards(unsigned char* first, std::size_t size) noexcept {
    for (std::size_t step = 0; step < kGuard; ++step) {
        *(first - kGuard + step) = kGuardByte;
        first[size + step] = kGuardByte;
    }
}

void poison_guards(unsigned char const* first, std::size_t size) noexcept {
    ::foundation::os::poison_bytes(first - kGuard, kGuard);
    ::foundation::os::poison_bytes(first + size, kGuard);
}

void unpoison_guards(unsigned char const* first, std::size_t size) noexcept {
    ::foundation::os::unpoison_bytes(first - kGuard, kGuard);
    ::foundation::os::unpoison_bytes(first + size, kGuard);
}

[[gnu::no_sanitize_thread]] void check_guards(::foundation::core::TextView check, unsigned char const* first,
                                              std::size_t size, std::size_t to_offset,
                                              std::size_t from_offset) noexcept {
    for (std::size_t step = 0; step < kGuard; ++step) {
        if (*(first - kGuard + step) != kGuardByte) refuse(check, size, to_offset, from_offset, step - kGuard);
        if (first[size + step] != kGuardByte) refuse(check, size, to_offset, from_offset, size + step);
    }
}

// The copy phase.

template <class Forms>
[[gnu::no_sanitize_thread]] void check_copy(unsigned char* target, unsigned char const* source, std::size_t size,
                                            std::size_t to_offset, std::size_t from_offset,
                                            std::size_t stream) noexcept {
    unsigned char* const to = target + kGuard + to_offset;
    unsigned char const* const from = source + kGuard + from_offset;
    for (std::size_t at = 0; at < size; ++at) {
        to[at] = static_cast<unsigned char>(from[at] ^ 0xFFU);
    }
    set_guards(to, size);
    poison_guards(to, size);
    poison_guards(from, size);
    Forms::copy(Runs{.target = to, .source = from}, size, stream);
    unpoison_guards(from, size);
    unpoison_guards(to, size);
    check_guards("copy", to, size, to_offset, from_offset);
    for (std::size_t at = 0; at < size; ++at) {
        if (to[at] != from[at]) refuse("copy", size, to_offset, from_offset, at);
    }
}

// The source block keeps its pattern after a phase that reads it.
[[gnu::no_sanitize_thread]] void check_pattern(unsigned char const* block, std::size_t bytes) noexcept {
    for (std::size_t at = 0; at < bytes; ++at) {
        if (block[at] != pattern_at(at)) refuse("source of the copies", bytes, 0, 0, at);
    }
}

template <class Forms>
[[nodiscard]] std::uint64_t run_copies(Blocks const& blocks, Bounds const& bounds) noexcept {
    std::uint64_t checks = 0;
    for (std::size_t at = 0; at < kBlockBytes; ++at) {
        blocks.second[at] = pattern_at(at);
    }
    // A size below the threshold takes the plain stores, which the pass of
    // the largest threshold runs.
    ::foundation::core::FixedArray<std::size_t, 3> const streams{kNoStream, 0, 2048};
    for (std::size_t const stream : streams) {
        if (!Forms::takes_threshold && stream != kNoStream) continue;
        std::size_t const eight_chunks = 8 * kChunkBytes + 1;
        std::size_t const first_size =
            stream == kNoStream ? Forms::first_copy : (stream > eight_chunks ? stream : eight_chunks);
        for (std::size_t size = first_size; size <= bounds.pairs_to; ++size) {
            for (std::size_t to_offset = 0; to_offset < kAlignments; ++to_offset) {
                for (std::size_t from_offset = 0; from_offset < kAlignments; ++from_offset) {
                    check_copy<Forms>(blocks.first, blocks.second, size, to_offset, from_offset, stream);
                    ++checks;
                }
            }
        }
        for (std::size_t size = first_size > bounds.pairs_to ? first_size : bounds.pairs_to + 1; size <= kLongest;
             ++size) {
            if (!is_long_size_of(size, bounds)) continue;
            for (std::size_t const distance : kPageDistances) {
                for (std::size_t const to_offset : kLongOffsets) {
                    for (std::size_t const from_offset : kLongOffsets) {
                        check_copy<Forms>(blocks.first, blocks.second, size, distance + to_offset, from_offset, stream);
                        ++checks;
                    }
                }
            }
        }
    }
    for (std::size_t const size : kEachDistanceSizes) {
        if (size < Forms::first_copy) continue;
        for (std::size_t distance = 0; distance < kPage; ++distance) {
            check_copy<Forms>(blocks.first, blocks.second, size, distance, 0, kNoStream);
            ++checks;
        }
    }
    check_pattern(blocks.second, kBlockBytes);
    return checks;
}

// The move phase.

// A move of size bytes in the moving block, through the body, which gets the two
// runs.
template <class Body>
[[gnu::no_sanitize_thread]] void check_move(Blocks const& blocks, std::size_t size, std::size_t to_first,
                                            std::size_t from_first, Body const& move) noexcept {
    std::size_t const low = (to_first < from_first ? to_first : from_first) - kGuard;
    std::size_t const high = (to_first < from_first ? from_first : to_first) + size + kGuard;
    for (std::size_t at = low; at < high; ++at) {
        blocks.moving[at] = pattern_at(at);
    }
    ::foundation::os::poison_bytes(blocks.moving + low, kGuard);
    ::foundation::os::poison_bytes(blocks.moving + high - kGuard, kGuard);
    move(Runs{.target = blocks.moving + to_first, .source = blocks.moving + from_first});
    ::foundation::os::unpoison_bytes(blocks.moving + low, kGuard);
    ::foundation::os::unpoison_bytes(blocks.moving + high - kGuard, kGuard);
    for (std::size_t at = low; at < high; ++at) {
        bool const is_target = at >= to_first && at < to_first + size;
        if (blocks.moving[at] != pattern_at(is_target ? from_first + (at - to_first) : at)) {
            refuse("move", size, to_first, from_first, at);
        }
    }
}

template <class Forms>
[[nodiscard]] std::uint64_t run_moves(Blocks const& blocks, Bounds const& bounds) noexcept {
    constexpr std::size_t base = kGuard + 2 * kLongest + 128;
    std::uint64_t checks = 0;
    auto const check_both = [&blocks, &checks](std::size_t size, std::size_t first, std::size_t shift) noexcept {
        auto const move = [size](Runs runs) noexcept { Forms::move(runs, size); };
        check_move(blocks, size, first + shift, first, move);
        check_move(blocks, size, first, first + shift, move);
        checks += 2;
    };
    for (std::size_t const offset : kLongOffsets) {
        for (std::size_t size = 0; size <= bounds.moves_to; ++size) {
            for (std::size_t shift = 0; shift <= size + 1; ++shift) {
                check_both(size, base + offset, shift);
            }
        }
        for (std::size_t size = bounds.moves_to + 1; size <= kLongest; ++size) {
            if (!is_long_size_of(size, bounds)) continue;
            ::foundation::core::FixedArray<std::size_t, 17> const shifts{
                1, 2, 15, 16, 17, 31, 32, 33, 63, 64, 65, 72, 255, 512, size / 2, size - 1, size + 1};
            for (std::size_t const shift : shifts) {
                check_both(size, base + offset, shift);
            }
        }
    }
    return checks;
}

// The fill phase.

template <class Forms>
[[gnu::no_sanitize_thread]] void check_fill(unsigned char* target, std::size_t size, std::size_t offset,
                                            unsigned char value) noexcept {
    unsigned char* const to = target + offset;
    for (std::size_t at = 0; at < size; ++at) {
        to[at] = static_cast<unsigned char>(value ^ 0xFFU);
    }
    set_guards(to, size);
    poison_guards(to, size);
    Forms::fill(to, value, size);
    unpoison_guards(to, size);
    check_guards("fill", to, size, offset, value);
    for (std::size_t at = 0; at < size; ++at) {
        if (to[at] != value) refuse("fill", size, offset, value, at);
    }
}

template <class Forms>
[[nodiscard]] std::uint64_t run_fills(Blocks const& blocks, Bounds const& bounds) noexcept {
    std::uint64_t checks = 0;
    ::foundation::core::FixedArray<unsigned char, 3> const values{0x00, 0x5A, 0xFF};
    for (std::size_t size = 0; size <= kLongest; ++size) {
        if (size > bounds.pairs_to && !is_long_size_of(size, bounds)) continue;
        for (std::size_t const place : kPagePlaces) {
            for (std::size_t offset = 0; offset < kAlignments; ++offset) {
                for (unsigned char const value : values) {
                    check_fill<Forms>(blocks.first, size, place + offset, value);
                    ++checks;
                }
            }
        }
    }
    return checks;
}

// The compare phase.

// Two ranges of the same bytes at two alignments, with their guards poisoned
// for the whole life of the pair.  The guards beside the two ranges differ,
// so a form that reads one gives a difference in each build.
struct ComparePair final {
    unsigned char* left = nullptr;
    unsigned char* right = nullptr;
    std::size_t size = 0;
    std::size_t left_offset = 0;
    std::size_t right_offset = 0;
};

template <class Forms>
void expect_order(ComparePair const& pair, int expected, std::size_t at) noexcept {
    Runs const runs{.target = pair.left, .source = pair.right};
    if (Forms::compare(runs, pair.size) != expected) {
        refuse("compare", pair.size, pair.left_offset, pair.right_offset, at);
    }
    if (Forms::is_equal(runs, pair.size) != (expected == 0)) {
        refuse("equality", pair.size, pair.left_offset, pair.right_offset, at);
    }
}

// One byte that differs at a position gives the difference of the two bytes
// as unsigned char, and a second one after it changes nothing.
template <class Forms>
[[gnu::no_sanitize_thread]] void check_difference(ComparePair const& pair, std::size_t at) noexcept {
    ::foundation::core::FixedArray<unsigned char, 4> const lefts{0x01, 0x80, 0xFF, 0x00};
    ::foundation::core::FixedArray<unsigned char, 4> const rights{0x02, 0x7F, 0x00, 0xFF};
    ::foundation::core::Index<4> const which =
        ::foundation::core::Index<4>::check((at + pair.left_offset) % 4).expect("a rest of 4");
    unsigned char const left = lefts.at(which);
    unsigned char const right = rights.at(which);
    unsigned char const kept = pair.left[at];
    int const expected = static_cast<int>(left) - static_cast<int>(right);
    pair.left[at] = left;
    pair.right[at] = right;
    expect_order<Forms>(pair, expected, at);
    std::size_t const last = pair.size - 1;
    if (at < last) {
        unsigned char const kept_last = pair.left[last];
        pair.left[last] = right;
        pair.right[last] = left;
        expect_order<Forms>(pair, expected, at);
        pair.left[last] = kept_last;
        pair.right[last] = kept_last;
    }
    pair.left[at] = kept;
    pair.right[at] = kept;
}

// Writes the pattern into both ranges of a pair, and a byte that differs beside
// each end of the two ranges.
[[gnu::no_sanitize_thread]] void write_equal_pair(ComparePair const& pair) noexcept {
    for (std::size_t at = 0; at < pair.size; ++at) {
        unsigned char const value = pattern_at(at);
        pair.left[at] = value;
        pair.right[at] = value;
    }
    *(pair.left - 1) = 0x00;
    *(pair.right - 1) = 0xFF;
    pair.left[pair.size] = 0x00;
    pair.right[pair.size] = 0xFF;
}

// Compares two equal ranges, then runs the body on the pair, whose guards
// stay poisoned.
template <class Forms, class Body>
[[gnu::no_sanitize_thread]] void with_equal_pair(Blocks const& blocks, std::size_t size, std::size_t left_offset,
                                                 std::size_t right_offset, Body&& body) noexcept {
    ComparePair const pair{.left = blocks.first + left_offset,
                           .right = blocks.second + right_offset,
                           .size = size,
                           .left_offset = left_offset,
                           .right_offset = right_offset};
    write_equal_pair(pair);
    poison_guards(pair.left, size);
    poison_guards(pair.right, size);
    expect_order<Forms>(pair, 0, size);
    body(pair);
    unpoison_guards(pair.right, size);
    unpoison_guards(pair.left, size);
}

// Checks each position of a range of at most 64 bytes at some of the pairs,
// and else the positions at the two ends, beside the edge of a unit and in
// the middle, and one that the two offsets give.  The pairs of a short size have
// more places than the size has bytes, so together they check each position.
template <class Forms>
[[nodiscard]] std::uint64_t check_pair(Blocks const& blocks, std::size_t size, std::size_t left_offset,
                                       std::size_t right_offset) noexcept {
    std::uint64_t checks = 1;
    with_equal_pair<Forms>(blocks, size, left_offset, right_offset, [&checks](ComparePair const& pair) noexcept {
        if (pair.size <= 64 && (pair.left_offset + pair.right_offset) % 8 == 0) {
            for (std::size_t at = 0; at < pair.size; ++at) {
                check_difference<Forms>(pair, at);
            }
            checks += pair.size;
        } else if (pair.size > 0) {
            std::size_t const drawn = (pair.left_offset * kAlignments + pair.right_offset) % pair.size;
            ::foundation::core::FixedArray<std::size_t, 9> const positions{
                0, 1, 31, 32, pair.size / 3, pair.size / 2, pair.size < 2 ? 0 : pair.size - 2, pair.size - 1, drawn};
            for (std::size_t const at : positions) {
                if (at >= pair.size) continue;
                check_difference<Forms>(pair, at);
                ++checks;
            }
        }
    });
    return checks;
}

template <class Forms>
[[nodiscard]] std::uint64_t run_compares(Blocks const& blocks, Bounds const& bounds) noexcept {
    std::uint64_t checks = 0;
    for (std::size_t const place : kPagePlaces) {
        std::size_t const last = place == kGuard ? bounds.compares_to : std::size_t{64};
        for (std::size_t size = 0; size <= last; ++size) {
            for (std::size_t left_offset = 0; left_offset < kAlignments; ++left_offset) {
                for (std::size_t right_offset = 0; right_offset < kAlignments; ++right_offset) {
                    checks += check_pair<Forms>(blocks, size, place + left_offset, place + right_offset);
                }
            }
        }
    }
    for (std::size_t size = bounds.compares_to + 1; size <= kLongest; ++size) {
        if (!is_long_size_of(size, bounds)) continue;
        for (std::size_t const left_offset : kLongOffsets) {
            for (std::size_t const right_offset : kLongOffsets) {
                checks += check_pair<Forms>(blocks, size, kGuard + left_offset, kGuard + right_offset);
            }
        }
    }
    return checks;
}

// The compares at each distance of the two ranges in a line.  A byte differs at each
// kPlaceStep-th position and at each of the last kRestBytes positions.  So each line
// of a turn holds a difference at some distance, and each unit that takes the rest of
// a range holds one at each distance.
template <class Forms>
[[nodiscard]] std::uint64_t run_places(Blocks const& blocks) noexcept {
    std::uint64_t checks = 0;
    auto const check_places = [&checks](ComparePair const& pair) noexcept {
        ++checks;
        for (std::size_t at = 0; at < pair.size; at += at + kRestBytes < pair.size ? kPlaceStep : std::size_t{1}) {
            check_difference<Forms>(pair, at);
            ++checks;
        }
    };
    for (std::size_t const size : kEachPlaceSizes) {
        for (std::size_t const left_offset : kEachPlaceOffsets) {
            for (std::size_t distance = 0; distance < kAlignments; ++distance) {
                with_equal_pair<Forms>(blocks, size, kGuard + left_offset, kGuard + left_offset + distance,
                                       check_places);
            }
        }
    }
    return checks;
}

// The searches phase.

// The sizes of a needle: each class of the compare of its middle up to two units.
inline constexpr ::foundation::core::FixedArray<std::size_t, 9> kNeedleSizes{2, 3, 4, 7, 9, 17, 18, 34, 41};
// The longest range that runs at each alignment: two turns of four units and one byte.
inline constexpr std::size_t kSearchesTo = 257;
// The bytes that the searches look for.  The bytes around one differ from it in one bit, the
// lowest or the highest, so an error of a carry in a word gives a wrong place.
inline constexpr ::foundation::core::FixedArray<unsigned char, 4> kWantedBytes{0x00, 0x80, 0x7F, 0x3A};

// Fills a range with bytes that are not the wanted one, and the guards with the wanted one.
[[gnu::no_sanitize_thread]] void write_searched(unsigned char* text, std::size_t size, unsigned char wanted) noexcept {
    for (std::size_t at = 0; at < size; ++at)
        text[at] = static_cast<unsigned char>((wanted ^ (at % 3 == 0 ? 0x80U : 0x01U)) & 0xFFU);
    for (std::size_t at = 1; at <= kGuard; ++at) {
        *(text - at) = wanted;
        text[size - 1 + at] = wanted;
    }
}

// The search of a byte at one place of the range: none, then one at a position, and then a
// second one after it.
template <class Forms>
[[gnu::no_sanitize_thread]] void check_byte_at(unsigned char* text, std::size_t size, std::size_t offset,
                                               unsigned char wanted, std::size_t at) noexcept {
    unsigned char const kept = text[at];
    unsigned char const kept_last = text[size - 1];
    text[at] = wanted;
    if (Forms::find_byte(text, size, wanted) != at) refuse("search of a byte", size, offset, wanted, at);
    text[size - 1] = wanted;
    if (Forms::find_byte(text, size, wanted) != at) refuse("search of the first byte", size, offset, wanted, at);
    text[size - 1] = kept_last;
    text[at] = kept;
}

template <class Forms>
[[nodiscard]] std::uint64_t check_byte_searches(unsigned char* block, std::size_t size, std::size_t offset) noexcept {
    unsigned char* const text = block + kGuard + offset;
    unsigned char const wanted =
        kWantedBytes.at(::foundation::core::Index<4>::check((size + offset) % 4).expect("a rest of 4"));
    write_searched(text, size, wanted);
    poison_guards(text, size);
    if (Forms::find_byte(text, size, wanted) != size) refuse("search of no byte", size, offset, wanted, size);
    std::uint64_t checks = 1;
    std::size_t const step = offset % 16 == 0 ? 1 : 7;
    for (std::size_t at = offset % step; at < size; at += step, ++checks)
        check_byte_at<Forms>(text, size, offset, wanted, at);
    if (size != 0) check_byte_at<Forms>(text, size, offset, wanted, size - 1);
    unpoison_guards(text, size);
    return checks;
}

// The search of a needle at a start.  Each start before it that has room holds the two ends of
// the needle with a wrong byte between them, and the guard after the range goes on with the
// needle, so a form that reads past the range finds one there.
template <class Forms>
[[nodiscard, gnu::no_sanitize_thread]] std::uint64_t
check_needle_searches(Blocks const& blocks, std::size_t size, std::size_t offset, std::size_t needle_size) noexcept {
    unsigned char* const needle = blocks.second + kGuard + offset;
    for (std::size_t at = 0; at < needle_size; ++at)
        needle[at] = static_cast<unsigned char>((0x80U + at * 3) & 0xFFU);
    unsigned char* const text = blocks.first + kGuard + offset;
    std::uint64_t checks = 0;
    std::size_t const starts = size - needle_size + 1;
    std::size_t const step = offset % 16 == 0 ? 1 : 5;
    for (std::size_t start = offset % step; start <= starts; start += step, ++checks) {
        write_searched(text, size, 0x3A);
        for (std::size_t at = 0; at < kGuard; ++at)
            text[size + at] = needle[(needle_size / 2 + at) % needle_size];
        for (std::size_t at = 0; at < needle_size / 2; ++at)
            text[size - needle_size / 2 + at] = needle[at];
        for (std::size_t decoy = 0; needle_size > 2 && decoy + needle_size <= start; decoy += needle_size) {
            for (std::size_t at = 0; at < needle_size; ++at)
                text[decoy + at] = needle[at];
            text[decoy + needle_size / 2] ^= 0x01;
        }
        bool const has_needle = start < starts;
        if (has_needle)
            for (std::size_t at = 0; at < needle_size; ++at)
                text[start + at] = needle[at];
        poison_guards(text, size);
        poison_guards(needle, needle_size);
        std::size_t const found = Forms::find_bytes(text, size, needle, needle_size);
        unpoison_guards(needle, needle_size);
        unpoison_guards(text, size);
        if (found != (has_needle ? start : size)) refuse("search of a needle", size, offset, needle_size, start);
    }
    return checks;
}

// The zero bytes of a word, which only the searches of aarch64 read: each byte beside each
// other one, at each place.
[[nodiscard]] std::uint64_t check_words() noexcept {
    std::uint64_t checks = 0;
    for (std::uint64_t low = 0; low < 256; ++low) {
        for (std::uint64_t high = 0; high < 256; ++high) {
            for (unsigned place = 0; place < 7; ++place, ++checks) {
                std::uint64_t const pair = low | high << 8U;
                std::uint64_t const word = (pair << (place * 8)) | ~(std::uint64_t{0xFFFF} << (place * 8));
                std::uint64_t const wanted = ((low == 0 ? 0x80U : 0U) | (high == 0 ? 0x8000U : 0U));
                if (forms::zero_bytes_of_word_(word) != wanted << (place * 8))
                    refuse("zero bytes of a word", 8, low, high, place);
            }
        }
    }
    return checks;
}

template <class Forms>
[[nodiscard]] std::uint64_t run_searches(Blocks const& blocks) noexcept {
    std::uint64_t checks = check_words();
    for (std::size_t size = 0; size <= kSearchesTo; ++size)
        for (std::size_t offset = 0; offset < kAlignments; ++offset)
            checks += check_byte_searches<Forms>(blocks.first, size, offset);
    for (std::size_t const needle_size : kNeedleSizes)
        for (std::size_t size = needle_size; size <= needle_size + 2 * 32 + 2; ++size)
            for (std::size_t const offset : kLongOffsets)
                checks += check_needle_searches<Forms>(blocks, size, offset, needle_size);
    return checks;
}

// The fence phase.

// The bytes with access between two pages with no access.
struct FencedBytes final {
    unsigned char* first = nullptr;
    unsigned char* end = nullptr;
    std::size_t held = 0;
};

// Two ranges of the size, each at the start or at the end of the bytes
// between two pages with no access: a fill, a copy with each class of
// stores, a compare, and a move by one byte in each direction.
template <class Forms>
void check_fences(FencedBytes const& target, FencedBytes const& source, std::size_t size) noexcept {
    ::foundation::core::FixedArray<bool, 2> const sides{false, true};
    ::foundation::core::FixedArray<std::size_t, 2> const streams{kNoStream, 0};
    for (bool const is_target_end : sides) {
        unsigned char* const to = is_target_end ? target.end - size : target.first;
        for (bool const is_source_end : sides) {
            Runs const runs{.target = to, .source = is_source_end ? source.end - size : source.first};
            for (std::size_t const stream : streams) {
                if (!Forms::takes_threshold && stream != kNoStream) continue;
                Forms::fill(to, kGuardByte, size);
                Forms::copy(runs, size, stream);
                if (Forms::compare(runs, size) != 0) {
                    refuse("copy beside a page with no access", size, is_target_end, is_source_end, 0);
                }
            }
        }
        if (size >= 1) {
            unsigned char* const beside = is_target_end ? to - 1 : to + 1;
            Forms::move(Runs{.target = to, .source = beside}, size);
            Forms::move(Runs{.target = beside, .source = to}, size);
        }
    }
}

// Maps bytes between two pages with no access, and gives them to the body.
// A region has a guard below its bytes only.  So the range of one map that
// ended holds two regions one after the other, and the guard of the second
// one is the fence at the end of the first one.
template <class Body>
void with_fenced_bytes(Body&& body) noexcept {
    namespace os = ::foundation::os;
    constexpr ::foundation::core::ByteCount usable{os::kGuardBytes};
    constexpr ::foundation::core::ByteCount range{4 * os::kGuardBytes};
    os::RegionAddress const address = [] {
        os::GuardedRegion const region = os::map_guarded_region(range).expect("the fence maps its range");
        return region.address();
    }();
    os::RegionAddress const next{static_cast<std::uint64_t>(address) + 2 * os::kGuardBytes};
    os::GuardedRegion low = os::map_guarded_region_at(address, usable).expect("the fence maps its bytes");
    os::GuardedRegion const high = os::map_guarded_region_at(next, usable).expect("the fence maps its end");
    unsigned char* const first = __builtin_bit_cast(unsigned char*, low.data_mut());
    std::size_t const held = low.usable_bytes();
    body(FencedBytes{.first = first, .end = first + held, .held = held});
}

// Writes the byte of the pattern into each byte between the two pages.
void write_pattern(FencedBytes const& source) noexcept {
    std::size_t position = 0;
    for (unsigned char* at = source.first; at != source.end; ++at) {
        *at = pattern_at(position);
        ++position;
    }
}

// Compares two equal ranges.  One starts after a page with no access or ends
// before one, and the other one starts at each place in a line.
template <class Forms>
[[nodiscard]] std::uint64_t check_compare_fences(FencedBytes const& target, FencedBytes const& source) noexcept {
    std::uint64_t checks = 0;
    Forms::fill(target.first, kGuardByte, target.held);
    Forms::fill(source.first, kGuardByte, source.held);
    ::foundation::core::FixedArray<bool, 2> const sides{false, true};
    for (std::size_t const size : kEachPlaceSizes) {
        for (bool const is_at_end : sides) {
            std::size_t const fenced = is_at_end ? target.held - size : 0;
            for (std::size_t place = 0; place < kAlignments; ++place) {
                Runs const first{.target = target.first + fenced, .source = source.first + place};
                Runs const second{.target = target.first + place, .source = source.first + fenced};
                if (Forms::compare(first, size) != 0 || Forms::compare(second, size) != 0) {
                    refuse("compare beside a page with no access", size, fenced, place, 0);
                }
                if (!Forms::is_equal(first, size) || !Forms::is_equal(second, size)) {
                    refuse("equality beside a page with no access", size, fenced, place, 0);
                }
                checks += 4;
            }
        }
    }
    return checks;
}

template <class Forms>
[[nodiscard]] std::uint64_t run_fences() noexcept {
    std::uint64_t checks = 0;
    with_fenced_bytes([&checks](FencedBytes const& target) noexcept {
        with_fenced_bytes([&target, &checks](FencedBytes const& source) noexcept {
            write_pattern(source);
            for (std::size_t size = 0; size <= kLongest; ++size) {
                check_fences<Forms>(target, source, size);
                ++checks;
            }
            checks += check_compare_fences<Forms>(target, source);
        });
    });
    return checks;
}

// The constant counts: each count to 80, and the counts beside an edge of a
// class at a chunk of 16, 32 or 64 bytes.
inline constexpr std::size_t kEachConstantTo = 80;
inline constexpr ::foundation::core::FixedArray<std::size_t, 16> kConstantEdges{
    96, 97, 127, 128, 129, 191, 192, 255, 256, 257, 384, 511, 512, 513, 1024, 1025};

inline constexpr std::size_t kConstantCounts = kEachConstantTo + kConstantEdges.size();

// The constant count at a place below kConstantCounts.
[[nodiscard]] constexpr std::size_t constant_count_at(std::size_t place) noexcept {
    if (place < kEachConstantTo) return place + 1;
    return kConstantEdges.at(::foundation::core::Index<kConstantEdges.size()>::check(place - kEachConstantTo)
                                 .expect("a place past the edges names no count"));
}

// True for a count that has a form: at most eight chunks.
[[nodiscard]] constexpr bool has_constant_form(std::size_t size) noexcept { return size <= 8 * kChunkBytes; }

// True for a count of the short list: each count to 33, and each edge.  It keeps the
// compile of the harness small, for the roads whose bytes another check holds too:
//   - A copy and a fill of a run whose count GCC knows take the builtin of GCC, so the
//     harness tests where the entry stops to take it and not each count of the builtin.
//   - A copy of two runs apart has the pieces of the form of two runs that can overlap,
//     which takes each count.
[[nodiscard]] constexpr bool is_listed_count(std::size_t size) noexcept { return size <= 33 || size > kEachConstantTo; }

// The road of a copy of a constant count.  The first one takes each count that has a
// form, and the other ones take the short list:
//   form          the form of two runs that can overlap
//   apart_fixed   copy_fixed of two runs apart, which has a form of its own
//   apart_run     copy_run of two runs apart, with a count that GCC knows
//   overlap_run   the same call for two runs that can overlap
enum class ConstantRoad : std::uint8_t {
    form,
    apart_fixed,
    apart_run,
    overlap_run,
};

[[nodiscard]] constexpr bool has_road(ConstantRoad road, std::size_t size) noexcept {
    return road == ConstantRoad::form ? has_constant_form(size) : is_listed_count(size);
}

// The copy of size bytes through a road of that constant count.  A size with no such
// road copies nothing, which the check of the bytes refuses.  Only this function
// and the next two hold a body for each count, so the loops of the check compile
// one time.
template <ConstantRoad Road>
[[gnu::noinline]] void copy_constant_count(Runs runs, std::size_t size) noexcept {
    using ::foundation::os::RunRelation;
    auto const copy_when = [runs, size]<std::size_t Bytes>(std::integral_constant<std::size_t, Bytes>) noexcept {
        if constexpr (!has_road(Road, Bytes)) {
            return;
        } else if constexpr (Road == ConstantRoad::apart_fixed) {
            if (size == Bytes) ::foundation::os::copy_fixed<Bytes, RunRelation::apart>(runs.target, runs.source);
        } else if constexpr (Road == ConstantRoad::apart_run) {
            if (size == Bytes) ::foundation::os::copy_run<RunRelation::apart>(runs.target, runs.source, Bytes);
        } else if constexpr (Road == ConstantRoad::overlap_run) {
            if (size == Bytes) ::foundation::os::copy_run<RunRelation::may_overlap>(runs.target, runs.source, Bytes);
        } else {
            if (size == Bytes) forms::copy_constant_<Bytes>(runs.target, runs.source);
        }
    };
    [&copy_when]<std::size_t... Place>(std::index_sequence<Place...>) noexcept {
        (copy_when(std::integral_constant<std::size_t, constant_count_at(Place)>{}), ...);
    }(std::make_index_sequence<kConstantCounts>{});
}

// The fill of size bytes of the target through fill_run with a count that GCC knows.
template <::foundation::os::StoreClass Store>
[[gnu::noinline]] void fill_constant_count(Runs runs, unsigned char value, std::size_t size) noexcept {
    auto const fill_when = [runs, value, size]<std::size_t Bytes>(std::integral_constant<std::size_t, Bytes>) noexcept {
        if constexpr (is_listed_count(Bytes)) {
            if (size == Bytes) ::foundation::os::fill_run<Store>(runs.target, value, Bytes);
        }
    };
    [&fill_when]<std::size_t... Place>(std::index_sequence<Place...>) noexcept {
        (fill_when(std::integral_constant<std::size_t, constant_count_at(Place)>{}), ...);
    }(std::make_index_sequence<kConstantCounts>{});
}

// The equal compare of size bytes through the form of that constant count, or
// false for a size of no form.
[[nodiscard, gnu::noinline]] bool is_equal_constant_count(Runs runs, std::size_t size) noexcept {
    auto const is_equal_when = [runs, size]<std::size_t Bytes>(std::integral_constant<std::size_t, Bytes>) noexcept {
        if constexpr (Bytes <= forms::kEqualConstantBytes) {
            return size == Bytes && forms::equal_constant_<Bytes>(runs.target, runs.source);
        } else {
            return false;
        }
    };
    return [&is_equal_when]<std::size_t... Place>(std::index_sequence<Place...>) noexcept {
        return (is_equal_when(std::integral_constant<std::size_t, constant_count_at(Place)>{}) || ...);
    }(std::make_index_sequence<kConstantCounts>{});
}

// The copy of a constant count at each pair of kDoorOffsets, and, for a road of
// two runs that can overlap, by some shifts in each direction.
template <ConstantRoad Road>
[[nodiscard, gnu::no_sanitize_thread]] std::uint64_t check_constant_copy(Blocks const& blocks,
                                                                         std::size_t size) noexcept {
    std::uint64_t checks = 0;
    for (std::size_t const to_offset : kDoorOffsets) {
        for (std::size_t const from_offset : kDoorOffsets) {
            Runs const runs{.target = blocks.first + kGuard + to_offset,
                            .source = blocks.second + kGuard + from_offset};
            for (std::size_t at = 0; at < size; ++at)
                runs.target[at] = static_cast<unsigned char>(runs.source[at] ^ 0xFFU);
            set_guards(runs.target, size);
            copy_constant_count<Road>(runs, size);
            check_guards("copy of a constant count", runs.target, size, to_offset, from_offset);
            for (std::size_t at = 0; at < size; ++at) {
                if (runs.target[at] != runs.source[at])
                    refuse("copy of a constant count", size, to_offset, from_offset, at);
            }
            ++checks;
        }
    }
    if constexpr (Road == ConstantRoad::apart_fixed || Road == ConstantRoad::apart_run) return checks;
    ::foundation::core::FixedArray<std::size_t, 8> const shifts{0, 1, 3, 8, 16, 33, size / 2, size - 1};
    std::size_t const end = 2 * (kGuard + size) + 64;
    for (std::size_t const shift : shifts) {
        for (bool const is_up : ::foundation::core::FixedArray<bool, 2>{false, true}) {
            std::size_t const to_first = kGuard + (is_up ? 0 : shift);
            std::size_t const from_first = kGuard + (is_up ? shift : 0);
            for (std::size_t at = 0; at < end; ++at)
                blocks.moving[at] = pattern_at(at);
            copy_constant_count<Road>(Runs{.target = blocks.moving + to_first, .source = blocks.moving + from_first},
                                      size);
            for (std::size_t at = 0; at < end; ++at) {
                bool const is_target = at >= to_first && at < to_first + size;
                if (blocks.moving[at] != pattern_at(is_target ? from_first + (at - to_first) : at)) {
                    refuse("move of a constant count", size, to_first, from_first, at);
                }
            }
            ++checks;
        }
    }
    return checks;
}

// The fill of a constant count at each of kDoorOffsets, with two values.
template <::foundation::os::StoreClass Store>
[[nodiscard, gnu::no_sanitize_thread]] std::uint64_t check_constant_fill(Blocks const& blocks,
                                                                         std::size_t size) noexcept {
    std::uint64_t checks = 0;
    for (std::size_t const offset : kDoorOffsets) {
        for (unsigned char const value : ::foundation::core::FixedArray<unsigned char, 2>{0x00, 0x5A}) {
            Runs const runs{.target = blocks.first + kGuard + offset};
            for (std::size_t at = 0; at < size; ++at)
                runs.target[at] = static_cast<unsigned char>(value ^ 0xFFU);
            set_guards(runs.target, size);
            fill_constant_count<Store>(runs, value, size);
            check_guards("fill of a constant count", runs.target, size, offset, 0);
            for (std::size_t at = 0; at < size; ++at) {
                if (runs.target[at] != value) refuse("fill of a constant count", size, offset, 0, at);
            }
            ++checks;
        }
    }
    return checks;
}

// The fill of words of one width: each count to kEachConstantTo words, and the counts
// beside an edge of a class, at each place of a word in a line.  The word holds a
// different value in each byte, so a store at a wrong place in a word shows.  The
// place at the end of a page takes the arm without the masked store.
template <class Word>
[[nodiscard, gnu::no_sanitize_thread]] std::uint64_t check_word_fills(Blocks const& blocks) noexcept {
    constexpr std::size_t width = sizeof(Word);
    constexpr Word word = ::foundation::core::wrapping_narrow<Word>(std::uint64_t{0xF1E2D3C4B5A69788});
    std::uint64_t checks = 0;
    for (std::size_t place = 0; place < kConstantCounts; ++place) {
        std::size_t const count = constant_count_at(place) - 1;
        std::size_t const size = count * width;
        for (std::size_t const page_place : kPagePlaces) {
            for (std::size_t offset = 0; offset < kAlignments; offset += width) {
                Runs const runs{.target = blocks.first + page_place + offset};
                for (std::size_t at = 0; at < size; ++at)
                    runs.target[at] = kGuardByte;
                set_guards(runs.target, size);
                poison_guards(runs.target, size);
                forms::fill_words_(runs.target, count, word);
                unpoison_guards(runs.target, size);
                check_guards("fill of words", runs.target, size, offset, width);
                for (std::size_t at = 0; at < size; ++at) {
                    auto const expected = static_cast<unsigned char>((std::uint64_t{word} >> (at % width * 8)) & 0xFFU);
                    if (runs.target[at] != expected) refuse("fill of words", size, offset, width, at);
                }
                ++checks;
            }
        }
    }
    return checks;
}

// The equal compare of a constant count, of two ranges with no byte that differs
// and with each one.
[[nodiscard, gnu::no_sanitize_thread]] std::uint64_t check_constant_equal(Blocks const& blocks,
                                                                          std::size_t size) noexcept {
    std::uint64_t checks = 1;
    ComparePair const pair{.left = blocks.first + kGuard + 1,
                           .right = blocks.moving + kGuard + 3,
                           .size = size,
                           .left_offset = 1,
                           .right_offset = 3};
    Runs const runs{.target = pair.left, .source = pair.right};
    write_equal_pair(pair);
    if (!is_equal_constant_count(runs, size)) refuse("equal of a constant count", size, 1, 3, size);
    for (std::size_t at = 0; at < size; ++at) {
        for (unsigned char const bit : ::foundation::core::FixedArray<unsigned char, 2>{0x01, 0x80}) {
            pair.right[at] = static_cast<unsigned char>(pair.right[at] ^ bit);
            if (is_equal_constant_count(runs, size)) refuse("equal of a constant count", size, 1, 3, at);
            pair.right[at] = static_cast<unsigned char>(pair.right[at] ^ bit);
            ++checks;
        }
    }
    return checks;
}

[[nodiscard]] std::uint64_t check_constant_counts(Blocks const& blocks) noexcept {
    for (std::size_t at = 0; at < kBlockBytes; ++at)
        blocks.second[at] = pattern_at(at);
    std::uint64_t checks = 0;
    for (std::size_t place = 0; place < kConstantCounts; ++place) {
        std::size_t const size = constant_count_at(place);
        if (has_constant_form(size)) checks += check_constant_copy<ConstantRoad::form>(blocks, size);
        if (is_listed_count(size)) {
            checks += check_constant_copy<ConstantRoad::apart_fixed>(blocks, size);
            checks += check_constant_copy<ConstantRoad::apart_run>(blocks, size);
            checks += check_constant_copy<ConstantRoad::overlap_run>(blocks, size);
            checks += check_constant_fill<::foundation::os::StoreClass::by_start_fact>(blocks, size);
            checks += check_constant_fill<::foundation::os::StoreClass::past_caches>(blocks, size);
        }
        if (size <= forms::kEqualConstantBytes) checks += check_constant_equal(blocks, size);
    }
    return checks;
}

// The shapes of a short run: the bytes of an element, and the most elements.
// Elements of 8, 16, 24 and 64 bytes move in words of 8 bytes, those of 4 and 12
// bytes in words of 4 bytes, and each other one takes wide units at both ends.
struct ShortShape final {
    std::size_t element = 0;
    std::size_t most = 0;
};
inline constexpr ::foundation::core::FixedArray<ShortShape, 12> kShortShapes{
    ShortShape{8, 16},  ShortShape{8, 5},   ShortShape{16, 8}, ShortShape{24, 5}, ShortShape{64, 2}, ShortShape{4, 32},
    ShortShape{12, 10}, ShortShape{1, 128}, ShortShape{1, 7},  ShortShape{2, 64}, ShortShape{3, 42}, ShortShape{6, 21}};

[[nodiscard]] constexpr ShortShape short_shape_at(std::size_t place) noexcept {
    return kShortShapes.at(
        ::foundation::core::Index<kShortShapes.size()>::check(place).expect("a place past the shapes"));
}

// The copy of size bytes through the form of the shape at a place.
[[gnu::noinline]] void copy_short_count(Runs runs, std::size_t place, std::size_t size) noexcept {
    auto const copy_when = [runs, place, size]<std::size_t Place>(std::integral_constant<std::size_t, Place>) noexcept {
        constexpr ShortShape shape = short_shape_at(Place);
        if (place == Place) {
            forms::copy_short_<shape.element * shape.most, shape.element>(runs.target, runs.source, size);
        }
    };
    [&copy_when]<std::size_t... Place>(std::index_sequence<Place...>) noexcept {
        (copy_when(std::integral_constant<std::size_t, Place>{}), ...);
    }(std::make_index_sequence<kShortShapes.size()>{});
}

// Each byte of the target holds a value other than its source before the copy,
// and the byte of its source after it.
template <class Body>
[[gnu::no_sanitize_thread]] void check_short_bytes(Runs runs, std::size_t size, std::size_t to_place,
                                                   std::size_t from_place, Body const& copy) noexcept {
    for (std::size_t at = 0; at < size; ++at)
        runs.target[at] = static_cast<unsigned char>(runs.source[at] ^ 0xFFU);
    copy();
    for (std::size_t at = 0; at < size; ++at) {
        if (runs.target[at] != runs.source[at]) refuse("copy of a short run", size, to_place, from_place, at);
    }
}

// Each count of the shape at a place, with each pair of kDoorOffsets between
// guards, and with each range at the start or at the end of the bytes between
// two pages with no access.
[[nodiscard]] std::uint64_t check_short_shape(Blocks const& blocks, std::size_t place, FencedBytes const& target,
                                              FencedBytes const& source) noexcept {
    std::uint64_t checks = 0;
    ShortShape const shape = short_shape_at(place);
    for (std::size_t count = 0; count <= shape.most; ++count) {
        std::size_t const size = count * shape.element;
        for (std::size_t const to_offset : kDoorOffsets) {
            for (std::size_t const from_offset : kDoorOffsets) {
                Runs const runs{.target = blocks.first + kGuard + to_offset,
                                .source = blocks.second + kGuard + from_offset};
                set_guards(runs.target, size);
                check_short_bytes(runs, size, to_offset, from_offset, [runs, place, size]() noexcept {
                    poison_guards(runs.target, size);
                    poison_guards(runs.source, size);
                    copy_short_count(runs, place, size);
                    unpoison_guards(runs.source, size);
                    unpoison_guards(runs.target, size);
                });
                check_guards("copy of a short run", runs.target, size, to_offset, from_offset);
                ++checks;
            }
        }
        for (bool const is_target_end : ::foundation::core::FixedArray<bool, 2>{false, true}) {
            for (bool const is_source_end : ::foundation::core::FixedArray<bool, 2>{false, true}) {
                Runs const runs{.target = is_target_end ? target.end - size : target.first,
                                .source = is_source_end ? source.end - size : source.first};
                check_short_bytes(runs, size, is_target_end, is_source_end,
                                  [runs, place, size]() noexcept { copy_short_count(runs, place, size); });
                ++checks;
            }
        }
    }
    return checks;
}

[[nodiscard]] std::uint64_t check_short_runs(Blocks const& blocks) noexcept {
    for (std::size_t at = 0; at < kBlockBytes; ++at)
        blocks.second[at] = pattern_at(at);
    std::uint64_t checks = 0;
    with_fenced_bytes([&blocks, &checks](FencedBytes const& target) noexcept {
        with_fenced_bytes([&blocks, &target, &checks](FencedBytes const& source) noexcept {
            write_pattern(source);
            for (std::size_t place = 0; place < kShortShapes.size(); ++place)
                checks += check_short_shape(blocks, place, target, source);
        });
    });
    return checks;
}

// The overlaps that the copy that loads ahead permits (copy_up_ahead_ of
// foundation/core/MemoryForms.h): the target above the source by each count to
// five chunks, and below it by some counts.  No public entry gives the form an
// overlap.  Two ranges apart keep their bytes also when the loads run less far
// ahead, so only these overlaps show how far they run.  With loads one block of
// four chunks ahead, a target more than four chunks above gets wrong bytes.
[[nodiscard]] std::uint64_t check_ahead_overlaps(Blocks const& blocks) noexcept {
    constexpr std::size_t farthest = 5 * kChunkBytes;
    ::foundation::core::FixedArray<std::size_t, 6> const below{1, 63, 64, farthest, 8 * kChunkBytes + 1, 1000};
    ::foundation::core::FixedArray<std::size_t, 4> const sizes{kPage, kPage + 1, 5000, 2 * kPage};
    std::uint64_t checks = 0;
    for (std::size_t const size : sizes) {
        auto const move = [size](Runs runs) noexcept { forms::copy_up_ahead_(runs.target, runs.source, size); };
        for (std::size_t shift = 1; shift <= farthest; ++shift) {
            check_move(blocks, size, kGuard + shift, kGuard, move);
            ++checks;
        }
        for (std::size_t const shift : below) {
            check_move(blocks, size, kGuard, kGuard + shift, move);
            ++checks;
        }
    }
    return checks;
}

// The blocks of the phases, which each run of a program uses one time.
[[nodiscard]] Blocks blocks_of_program() noexcept {
    alignas(kPage) static constinit unsigned char first[kBlockBytes]{};
    alignas(kPage) static constinit unsigned char second[kBlockBytes]{};
    alignas(kPage) static constinit unsigned char moving[kMoveBlockBytes]{};
    return Blocks{.first = first, .second = second, .moving = moving};
}

// Runs one phase of the harness on ApartForms.  The move and the compare have
// one body with LevelForms, so only the phases with a form of its own run.
[[nodiscard, maybe_unused]] std::uint64_t run_apart_phase(MemoryPhase phase, MemoryScope scope) noexcept {
    Bounds const bounds = bounds_of(scope);
    switch (phase) {
        case MemoryPhase::copy:
            return run_copies<ApartForms>(blocks_of_program(), bounds);
        case MemoryPhase::fill:
            return run_fills<ApartForms>(blocks_of_program(), bounds);
        case MemoryPhase::fence:
            return run_fences<ApartForms>();
        case MemoryPhase::doors:
            return check_constant_counts(blocks_of_program()) + check_short_runs(blocks_of_program())
                 + check_ahead_overlaps(blocks_of_program()) + check_word_fills<std::uint16_t>(blocks_of_program())
                 + check_word_fills<std::uint32_t>(blocks_of_program())
                 + check_word_fills<std::uint64_t>(blocks_of_program());
        case MemoryPhase::move:
        case MemoryPhase::compare:
        case MemoryPhase::places:
        case MemoryPhase::searches:
        default:
            ::foundation::core::fatal("the forms of two ranges apart have the phases copy, fill, fence and doors");
    }
}

// Runs one phase of the harness on the forms, and gives the count of the
// checks.  Complexity: the checks of the scope, each linear in its size.
template <class Forms>
[[nodiscard]] std::uint64_t run_phase(MemoryPhase phase, MemoryScope scope) noexcept {
    Blocks const blocks = blocks_of_program();
    Bounds const bounds = bounds_of(scope);
    switch (phase) {
        case MemoryPhase::copy:
            return run_copies<Forms>(blocks, bounds);
        case MemoryPhase::move:
            return run_moves<Forms>(blocks, bounds);
        case MemoryPhase::fill:
            return run_fills<Forms>(blocks, bounds);
        case MemoryPhase::compare:
            return run_compares<Forms>(blocks, bounds);
        case MemoryPhase::places:
            return run_places<Forms>(blocks);
        case MemoryPhase::searches:
            // The C symbols of the base hold no search.
            if constexpr (requires { &Forms::find_byte; }) {
                return run_searches<Forms>(blocks);
            } else {
                ::foundation::core::fatal("the C symbols have no search");
            }
        case MemoryPhase::fence:
            return run_fences<Forms>();
        case MemoryPhase::doors:
            return check_view_doors() + run_lines();
        default:
            ::foundation::core::fatal("the memory harness got a phase that it does not know");
    }
}

// One call of a form with the inputs of a property
// (test/fuzz/property/prop_memory_forms.cpp): a size of at most
// kLongestDrawn, two offsets of at most kFarthestDrawn, the stream threshold
// of a copy, and the position of the byte that differs in a compare, which
// counts from the start of the range again after its end.
inline constexpr std::size_t kLongestDrawn = 16 * kPage;
inline constexpr std::size_t kFarthestDrawn = 2 * kPage;

struct DrawnCall {
    MemoryPhase phase = MemoryPhase::copy;
    std::uint8_t value = 0;
    std::size_t size = 0;
    std::size_t first_offset = 0;
    std::size_t second_offset = 0;
    std::size_t stream = 0;
    std::size_t position = 0;
};

// Checks a drawn call of the copy, the move, the fill or the compare.
// Complexity: linear in the size.
template <class Forms>
void check_drawn_call(DrawnCall const& call) noexcept {
    CRUCIBLE_FATAL_INVARIANT(call.size <= kLongestDrawn && call.first_offset <= kFarthestDrawn
                             && call.second_offset <= kFarthestDrawn);
    constexpr std::size_t bytes = kLongestDrawn + kFarthestDrawn + 2 * kGuard;
    alignas(kPage) static constinit unsigned char first[bytes]{};
    alignas(kPage) static constinit unsigned char second[bytes]{};
    Blocks const blocks{.first = first, .second = second, .moving = first};
    switch (call.phase) {
        case MemoryPhase::copy: {
            for (std::size_t at = 0; at < bytes; ++at) {
                second[at] = pattern_at(at);
            }
            check_copy<Forms>(first, second, call.size, call.first_offset, call.second_offset, call.stream);
            check_pattern(second, bytes);
            break;
        }
        case MemoryPhase::move:
            check_move(blocks, call.size, kGuard + call.first_offset, kGuard + call.second_offset,
                       [&call](Runs runs) noexcept { Forms::move(runs, call.size); });
            break;
        case MemoryPhase::fill:
            check_fill<Forms>(first, call.size, kGuard + call.first_offset, call.value);
            break;
        case MemoryPhase::compare:
            with_equal_pair<Forms>(blocks, call.size, kGuard + call.first_offset, kGuard + call.second_offset,
                                   [&call](ComparePair const& pair) noexcept {
                                       if (pair.size > 0) check_difference<Forms>(pair, call.position % pair.size);
                                   });
            break;
        case MemoryPhase::places:
        case MemoryPhase::searches:
        case MemoryPhase::fence:
        case MemoryPhase::doors:
        default:
            ::foundation::core::fatal("the memory harness draws no call of the phase places, searches, fence or doors");
    }
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace memory_harness

}  // namespace
