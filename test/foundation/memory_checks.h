#pragma once

// The check suite of the memory forms (test/foundation/test_os_memory.cpp).
//
// Each check compares one door with a loop of one byte: a copy of each size
// to 4 KiB at each pair of a set of alignments of the two addresses, a move of
// two overlapping windows of one block in each direction, a fill, and a
// compare with one different byte.  A guard of 16 bytes on each side of each
// window must keep its value.  A unit runs the suite on the doors of its own
// level (LevelDoors), and the unit of the test also runs it on the C symbols
// through the doors of foundation/core/Region.h (SymbolDoors of the unit).
//
// Each name is in an unnamed namespace, so each unit that includes the header
// keeps its own body of the suite, also in a program of units of several
// levels.

#include <foundation/AlignedBytes.h>
#include <foundation/Platform.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/MemoryLevel.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace memory_checks {

// The block of the suite: its first byte is on a line of 64 bytes, so each
// offset to 63 gives a different alignment of a window.
inline constexpr std::size_t kBlockAlignment = 64;
using AlignedBytes = ::foundation::AlignedBytes<kBlockAlignment>;
using Bytes = ::foundation::core::View<std::uint8_t>;
using SourceBytes = ::foundation::core::View<std::uint8_t const>;

inline constexpr std::size_t kLongestSize = 4096;
inline constexpr std::size_t kLongestSmallSize = 520;
inline constexpr std::size_t kGuardBytes = 16;
inline constexpr std::size_t kOffsetRoom = 160;
inline constexpr std::size_t kBlockBytes = kLongestSize + 2 * kOffsetRoom + 2 * kGuardBytes;
inline constexpr std::uint8_t kGuard = 0xA5;

// The byte of the pattern at a position: period 256, and no two neighbours
// equal.
[[nodiscard]] constexpr std::uint8_t pattern_at(std::size_t position) noexcept {
    return static_cast<std::uint8_t>((position * 131U + 17U) & 0xFFU);
}

[[nodiscard]] AlignedBytes mint_block(std::uint8_t value) noexcept {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    return ::foundation::mint_aligned_bytes(
               alloc, ::foundation::alloc::BlockBytes<kBlockAlignment>::template constant<kBlockBytes>())
        .fill(value);
}

[[nodiscard]] std::uint8_t byte_at(AlignedBytes const& block, std::size_t position) noexcept {
    return *block.view().get(position).expect("the position is in the block");
}

void set_byte(AlignedBytes& block, std::size_t position, std::uint8_t value) noexcept {
    *block.view().get(position).expect("the position is in the block") = value;
}

// The block with the pattern in each byte.
[[nodiscard]] AlignedBytes mint_pattern_block() noexcept {
    AlignedBytes block = mint_block(0);
    for (std::size_t position = 0; position < kBlockBytes; ++position) {
        set_byte(block, position, pattern_at(position));
    }
    return block;
}

// The doors of the forms of the level of the unit.
struct LevelDoors final {
    [[nodiscard]] static bool copy(Bytes to, SourceBytes from) noexcept {
        return ::foundation::os::copy_bytes_of_level(to, from).is_ok();
    }
    static void fill(Bytes to, std::uint8_t value) noexcept { ::foundation::os::fill_bytes_of_level(to, value); }
    [[nodiscard]] static int compare(SourceBytes left, SourceBytes right) noexcept {
        return ::foundation::os::compare_bytes_of_level(left, right).expect("the two windows have one count");
    }
    static constexpr bool gives_difference = true;
};

// Each size of the suite: each size to kLongestSmallSize, then each size to
// kLongestSize at and next to each multiple of 32.
template <class Body>
void for_each_size(Body&& body) {
    for (std::size_t size = 0; size <= kLongestSize; ++size) {
        std::size_t const rest = size % 32;
        if (size <= kLongestSmallSize || rest <= 1 || rest == 31) body(size);
    }
}

// The offsets of the two addresses: each pair of a set for a short size, and
// some pairs for a long one.
struct OffsetPair final {
    std::size_t first = 0;
    std::size_t second = 0;
};

template <class Body>
void for_each_offset_pair(std::size_t size, Body&& body) {
    ::foundation::core::FixedArray<std::size_t, 10> const offsets{0, 1, 3, 7, 8, 15, 16, 31, 32, 63};
    ::foundation::core::FixedArray<OffsetPair, 6> const long_pairs{
        OffsetPair{0, 0}, OffsetPair{1, 0}, OffsetPair{0, 1}, OffsetPair{7, 33}, OffsetPair{63, 63}, OffsetPair{31, 0}};
    if (size <= kLongestSmallSize) {
        for (std::size_t const first : offsets) {
            for (std::size_t const second : offsets)
                body(first, second);
        }
    } else {
        for (OffsetPair const& pair : long_pairs)
            body(pair.first, pair.second);
    }
}

// The guard of kGuardBytes on each side of a window keeps its value.
void check_guards(AlignedBytes const& block, std::size_t first, std::size_t size) noexcept {
    for (std::size_t step = 1; step <= kGuardBytes; ++step) {
        CRUCIBLE_FATAL_INVARIANT(byte_at(block, first - step) == kGuard);
        CRUCIBLE_FATAL_INVARIANT(byte_at(block, first + size - 1 + step) == kGuard);
    }
}

// A copy between two blocks: the window of the target holds the bytes of the
// window of the source, and the guards keep their value.  The check writes
// the guard value back into the window.
template <class Doors>
void check_copies(AlignedBytes& target, AlignedBytes const& source) noexcept {
    for_each_size([&target, &source](std::size_t size) noexcept {
        for_each_offset_pair(size, [&target, &source, size](std::size_t to_offset, std::size_t from_offset) noexcept {
            std::size_t const to_first = kGuardBytes + to_offset;
            std::size_t const from_first = kGuardBytes + from_offset;
            Bytes const to = target.view().window(to_first, size).expect("the window fits");
            SourceBytes const from = source.view().window(from_first, size).expect("the window fits");
            CRUCIBLE_FATAL_INVARIANT(Doors::copy(to, from));
            for (std::size_t index = 0; index < size; ++index) {
                CRUCIBLE_FATAL_INVARIANT(byte_at(target, to_first + index) == pattern_at(from_first + index));
                set_byte(target, to_first + index, kGuard);
            }
            check_guards(target, to_first, size);
        });
    });
}

// A move of two windows of one block that overlap, or that lie a shift
// apart: the window of the target holds the bytes that the window of the
// source held, and each other byte of the touched range keeps its value.
template <class Doors>
void check_move(AlignedBytes& block, std::size_t size, std::size_t to_first, std::size_t from_first) noexcept {
    std::size_t const low = (to_first < from_first ? to_first : from_first) - kGuardBytes;
    std::size_t const high = (to_first < from_first ? from_first : to_first) + size + kGuardBytes;
    for (std::size_t position = low; position < high; ++position) {
        set_byte(block, position, pattern_at(position));
    }
    Bytes const whole = block.view();
    Bytes const to = whole.window(to_first, size).expect("the window fits");
    SourceBytes const from = whole.window(from_first, size).expect("the window fits");
    CRUCIBLE_FATAL_INVARIANT(Doors::copy(to, from));
    for (std::size_t position = low; position < high; ++position) {
        bool const is_target = position >= to_first && position < to_first + size;
        std::uint8_t const expected = is_target ? pattern_at(from_first + (position - to_first)) : pattern_at(position);
        CRUCIBLE_FATAL_INVARIANT(byte_at(block, position) == expected);
    }
}

template <class Doors>
void check_moves(AlignedBytes& block) noexcept {
    constexpr std::size_t base = kGuardBytes + kOffsetRoom / 2;
    constexpr std::size_t widest_shift = 72;
    for (std::size_t size = 0; size <= 300; ++size) {
        for (std::size_t shift = 0; shift <= widest_shift; ++shift) {
            check_move<Doors>(block, size, base + shift, base);
            check_move<Doors>(block, size, base, base + shift);
        }
    }
    ::foundation::core::FixedArray<std::size_t, 12> const long_sizes{383,  511,  512,  513,  1023, 1024,
                                                                     1025, 2047, 2048, 2049, 3999, kLongestSize};
    ::foundation::core::FixedArray<std::size_t, 11> const long_shifts{1, 15, 16, 17, 31, 32, 33, 63, 64, 65, 72};
    for (std::size_t const size : long_sizes) {
        for (std::size_t const shift : long_shifts) {
            check_move<Doors>(block, size, base + shift, base);
            check_move<Doors>(block, size, base, base + shift);
        }
    }
}

// A fill: the window holds the value, and the guards keep theirs.
template <class Doors>
void check_fills(AlignedBytes& target) noexcept {
    ::foundation::core::FixedArray<std::uint8_t, 3> const values{0x00, 0x5A, 0xFF};
    for_each_size([&target, &values](std::size_t size) noexcept {
        for_each_offset_pair(size, [&target, &values, size](std::size_t to_offset, std::size_t second) noexcept {
            if (second != 0) return;
            std::size_t const to_first = kGuardBytes + to_offset;
            for (std::uint8_t const value : values) {
                Doors::fill(target.view().window(to_first, size).expect("the window fits"), value);
                for (std::size_t index = 0; index < size; ++index) {
                    CRUCIBLE_FATAL_INVARIANT(byte_at(target, to_first + index) == value);
                    set_byte(target, to_first + index, kGuard);
                }
                check_guards(target, to_first, size);
            }
        });
    });
}

// The sign of an int: -1, 0 or 1.
[[nodiscard]] constexpr int sign_of(int value) noexcept { return value < 0 ? -1 : (value > 0 ? 1 : 0); }

// A compare of two windows with the same bytes gives 0.  One different byte
// at the start, in the middle or at the end gives the difference of the two
// bytes as unsigned char, or its sign through the C symbol.
struct BytePair final {
    std::uint8_t left = 0;
    std::uint8_t right = 0;
};

template <class Doors>
void check_compares(AlignedBytes& left_block, AlignedBytes& right_block) noexcept {
    ::foundation::core::FixedArray<BytePair, 4> const pairs{BytePair{0x01, 0x02}, BytePair{0x80, 0x7F},
                                                            BytePair{0xFF, 0x00}, BytePair{0x00, 0xFF}};
    for_each_size([&left_block, &right_block, &pairs](std::size_t size) noexcept {
        for_each_offset_pair(size, [&, size](std::size_t left_offset, std::size_t right_offset) noexcept {
            if (size > kLongestSmallSize / 2 && left_offset > 8) return;
            std::size_t const left_first = kGuardBytes + left_offset;
            std::size_t const right_first = kGuardBytes + right_offset;
            for (std::size_t index = 0; index < size; ++index) {
                set_byte(left_block, left_first + index, pattern_at(index));
                set_byte(right_block, right_first + index, pattern_at(index));
            }
            SourceBytes const left = left_block.view().window(left_first, size).expect("the window fits");
            SourceBytes const right = right_block.view().window(right_first, size).expect("the window fits");
            CRUCIBLE_FATAL_INVARIANT(Doors::compare(left, right) == 0);
            if (size == 0) return;
            ::foundation::core::FixedArray<std::size_t, 3> const positions{0, size / 2, size - 1};
            for (std::size_t const position : positions) {
                for (BytePair const& pair : pairs) {
                    set_byte(left_block, left_first + position, pair.left);
                    set_byte(right_block, right_first + position, pair.right);
                    int const difference = static_cast<int>(pair.left) - static_cast<int>(pair.right);
                    int const result = Doors::compare(left, right);
                    CRUCIBLE_FATAL_INVARIANT(sign_of(result) == sign_of(difference));
                    if constexpr (Doors::gives_difference) {
                        CRUCIBLE_FATAL_INVARIANT(result == difference);
                    }
                    set_byte(left_block, left_first + position, pattern_at(position));
                    set_byte(right_block, right_first + position, pattern_at(position));
                }
            }
            // Two bytes that differ: the first gives the result, also when
            // the second is in another unit or at the other end of the range.
            ::foundation::core::FixedArray<std::size_t, 3> const firsts{0, size / 3, size / 2};
            for (std::size_t const first : firsts) {
                std::size_t const second = size - 1;
                if (first >= second) continue;
                set_byte(left_block, left_first + first, 0x01);
                set_byte(right_block, right_first + first, 0x02);
                set_byte(left_block, left_first + second, 0xFF);
                set_byte(right_block, right_first + second, 0x00);
                int const result = Doors::compare(left, right);
                CRUCIBLE_FATAL_INVARIANT(sign_of(result) == -1);
                if constexpr (Doors::gives_difference) {
                    CRUCIBLE_FATAL_INVARIANT(result == -1);
                }
                set_byte(left_block, left_first + first, pattern_at(first));
                set_byte(right_block, right_first + first, pattern_at(first));
                set_byte(left_block, left_first + second, pattern_at(second));
                set_byte(right_block, right_first + second, pattern_at(second));
            }
        });
    });
}

// A block of two pages that starts a page, for the ranges at the end of a
// page.  The forms of AVX-512BW take another path for a range there.
inline constexpr std::size_t kPageBytes = 4096;
inline constexpr std::size_t kPageEndBytes = 64;
using PageBytes = ::foundation::AlignedBytes<kPageBytes>;

[[nodiscard]] PageBytes mint_page_block(std::uint8_t value) noexcept {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    return ::foundation::mint_aligned_bytes(
               alloc, ::foundation::alloc::BlockBytes<kPageBytes>::template constant<2 * kPageBytes>())
        .fill(value);
}

[[nodiscard]] std::uint8_t page_byte_at(PageBytes const& block, std::size_t position) noexcept {
    return *block.view().get(position).expect("the position is in the block");
}

// Each fill that starts in the last 64 bytes of a page, and each compare of
// two ranges that start there, of each count up to 64 bytes, also one that
// crosses into the next page.  A fill writes the bytes of its range and no
// byte beside it.  A compare of two equal ranges gives 0, and a last byte
// that differs gives its sign.
template <class Doors>
void check_page_ends() noexcept {
    PageBytes target = mint_page_block(kGuard);
    PageBytes left = mint_page_block(0);
    PageBytes right = mint_page_block(0);
    for (std::size_t first = kPageBytes - kPageEndBytes; first < kPageBytes; ++first) {
        for (std::size_t size = 0; size <= kPageEndBytes; ++size) {
            Doors::fill(target.view().window(first, size).expect("the window fits"), 0x5A);
            CRUCIBLE_FATAL_INVARIANT(page_byte_at(target, first - 1) == kGuard);
            CRUCIBLE_FATAL_INVARIANT(page_byte_at(target, first + size) == kGuard);
            for (std::size_t index = 0; index < size; ++index) {
                CRUCIBLE_FATAL_INVARIANT(page_byte_at(target, first + index) == 0x5A);
                *target.view().get(first + index).expect("the position is in the block") = kGuard;
            }
            SourceBytes const left_window = left.view().window(first, size).expect("the window fits");
            SourceBytes const right_window = right.view().window(first, size).expect("the window fits");
            CRUCIBLE_FATAL_INVARIANT(Doors::compare(left_window, right_window) == 0);
            if (size == 0) continue;
            *right.view().get(first + size - 1).expect("the position is in the block") = 0x80;
            CRUCIBLE_FATAL_INVARIANT(sign_of(Doors::compare(left_window, right_window)) == -1);
            *right.view().get(first + size - 1).expect("the position is in the block") = 0;
        }
    }
}

// The copies of the long class between two blocks that start a page, at each
// distance of the target past the source in the page.  A distance below
// eight chunks of the widest level runs the copy down, and each other
// distance runs it up, so the two directions of a copy of two ranges apart
// each get the bytes of the source.
template <class Doors>
void check_page_distance_copies() noexcept {
    using CopyPages = ::foundation::AlignedBytes<kPageBytes>;
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    auto const mint_pages = [alloc](std::uint8_t value) noexcept {
        return ::foundation::mint_aligned_bytes(
                   alloc, ::foundation::alloc::BlockBytes<kPageBytes>::template constant<3 * kPageBytes>())
            .fill(value);
    };
    CopyPages source = mint_pages(0);
    for (std::size_t position = 0; position < 3 * kPageBytes; ++position) {
        *source.view().get(position).expect("the position is in the block") = pattern_at(position);
    }
    CopyPages const& reader = source;
    CopyPages target = mint_pages(kGuard);
    ::foundation::core::FixedArray<std::size_t, 6> const distances{0, 1, 14, 511, 512, 3000};
    ::foundation::core::FixedArray<std::size_t, 4> const sizes{513, 777, 2048, 4000};
    for (std::size_t const distance : distances) {
        for (std::size_t const size : sizes) {
            std::size_t const first = kGuardBytes + distance;
            CRUCIBLE_FATAL_INVARIANT(Doors::copy(target.view().window(first, size).expect("the window fits"),
                                                 reader.view().window(kGuardBytes, size).expect("the window fits")));
            CRUCIBLE_FATAL_INVARIANT(page_byte_at(target, first - 1) == kGuard);
            CRUCIBLE_FATAL_INVARIANT(page_byte_at(target, first + size) == kGuard);
            for (std::size_t index = 0; index < size; ++index) {
                CRUCIBLE_FATAL_INVARIANT(page_byte_at(target, first + index) == pattern_at(kGuardBytes + index));
                *target.view().get(first + index).expect("the position is in the block") = kGuard;
            }
        }
    }
}

// The stores of lines past the caches of the level of the unit: a run writes
// a word of its own to each line of an array, and a second run copies those
// lines to a second array.  After the end of each run, each word of each line
// holds its value, and the source of the copy keeps its words.
inline constexpr std::size_t kStoredLines = 1024;

void check_lines_past_caches() noexcept {
    using ::foundation::os::MemoryLine;
    using ::foundation::os::PastCacheStores;
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::HeapArray<MemoryLine> source = ::foundation::core::mint_heap_array(
        alloc, ::foundation::core::HeapCount<MemoryLine>::constant<kStoredLines>(), MemoryLine{});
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
            CRUCIBLE_FATAL_INVARIANT(word == expected);
        }
        for (std::uint64_t const word : (*copied).words()) {
            CRUCIBLE_FATAL_INVARIANT(word == expected);
        }
        ++copied;
        ++expected;
    }
}

// The whole suite on the doors.
template <class Doors>
void run_suite() noexcept {
    AlignedBytes const source = mint_pattern_block();
    AlignedBytes target = mint_block(kGuard);
    check_copies<Doors>(target, source);
    check_fills<Doors>(target);
    AlignedBytes moving = mint_pattern_block();
    check_moves<Doors>(moving);
    AlignedBytes left = mint_block(0);
    AlignedBytes right = mint_block(0);
    check_compares<Doors>(left, right);
    check_page_ends<Doors>();
    check_page_distance_copies<Doors>();
    check_lines_past_caches();
}

}  // namespace memory_checks

}  // namespace
