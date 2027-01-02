#pragma once

// The table of the cells of bench_alloc_cells: one cell is one piece of work
// of the allocator.
//
// Name
//   PATTERN/SIZE/TOTAL/THREADSt, such as "phase/4MiB/256MiB/1t".  The name is the key
//   of the cell in each ledger, so one name always means one work.  A change of
//   the work of a pattern gives the pattern a new name.
//   SIZE is the size of a block.  For a pattern with more sizes, the comment of
//   the pattern tells which one it is.
//   TOTAL is the sum of the bytes of the blocks that live at the same time at
//   the peak.  The bench ends the process when a cell has another sum.
//   The last part is the count of the threads.
//
// Cells
//   A cell is in the table when it takes a path of the allocator that no other
//   cell takes.  A ledger keeps each cell for ever, so a cell that only repeats
//   the values of a different one costs a row and says nothing.
//   The pattern fresh has one cell for each size class of a slot.  Its sizes go
//   up by 16 bytes to 128 bytes, and then by a quarter of a power of two to
//   2 MiB.  The rule is a rule of this table and not of the allocator, so a
//   change of the size classes changes no name.
//   Two cells are here only for their instructions.  fresh/4MiB takes a new span
//   for each block, and the median of a phase counts a reused one.
//   pair-zeroed/64B clears its block with the code for few bytes.
//   The five programs of real size take no path of their own.  They show what the
//   allocator holds for the sizes and the lives of a real program, which no made
//   pattern has.

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace alloc_cells {

using ::fixy::ByteCount;

inline constexpr std::size_t kKibibyte = std::size_t{1} << 10;
inline constexpr std::size_t kMebibyte = std::size_t{1} << 20;
inline constexpr std::size_t kGibibyte = std::size_t{1} << 30;

// The work of a cell.  The name of an enumerator, with a hyphen for each
// underscore, is the first part of the name of the cell and its family.
enum class Pattern : std::uint8_t {
    // The start of the root of the allocator and one block of 16 bytes.
    start_root,
    // Blocks are taken one after the other until the total stands, and they go
    // back one time.
    fresh,
    // One block is taken, written and given back, again and again.
    pair,
    // As pair, with a block whose bytes read zero.
    pair_zeroed,
    // As pair, with a block at an alignment.
    pair_aligned_64,
    pair_aligned_4096,
    pair_aligned_2097152,
    // Blocks are taken until the total stands, and they go back in the order of
    // the takes.  Then the same again.
    phase,
    // A phase of blocks of 1 KiB first, then phases of the size.
    small_first,
    // A phase of the size, then phases of blocks of 1 KiB last.
    small_last,
    // Phases of three sizes in turn: the size, two times and four times the size.
    three_sizes,
    // A list that doubles from the size on: a new block, a copy into it, and
    // the end of the old block.  No block grows in its place.
    doubling,
    // Each step takes and writes a new block, and the total then stands.  Then
    // it gives the oldest block back.
    rolling,
    // Blocks of 1 KiB fill the total, each 64th one survives, and phases of the
    // size take the rest.
    survivors,
    // Blocks of many sizes, from 64 bytes to less than the size.  A drawn block
    // goes for each one that needs its room.
    mix,
    // Arrays of the size fill an arena until the total stands, and the arena
    // ends.  Then the same again.  The first block of the arena holds 64 KiB, and
    // each next one is two times as large.  So for 256 MiB the last block also
    // holds 256 MiB, and the arrays use only its start.
    arena,
    // One phase, or the work of mix, and then a rest: the program calls the
    // allocator no more, and the purge of the host runs two periods.
    phase_rest,
    mix_rest,
    // Each thread does four phases, or the work of mix, on its share of the total.
    // Then each thread goes on with small blocks of its own, and the program
    // measures the memory that stays (bench_alloc_cells_turns.cpp).
    phase_work,
    mix_work,
    // The large blocks of a program of PyTorch, in its own order
    // (bench_alloc_cells_programs.h).  The size is the largest block.  The total is
    // the least memory that the program can have, so a peak beside its total shows
    // how far the allocator stands from it.  A cell writes few bytes: its peak is the
    // bytes of the pages that the program would write.
    program_resnet_same_size,
    program_resnet_new_sizes,
    program_gpt2_same_length,
    program_gpt2_new_lengths,
    program_bert_new_lengths,
    // Large blocks of many sizes, from a 16th of the size to less than the size.  A
    // drawn block goes for each one that needs its room, and the program writes a part
    // of each block: one word, a tenth, a half, each page, or each page of about every
    // second one and one word of the others.  The last one writes one word of each block
    // first, and later it writes each page (bench_alloc_cells_writers.cpp).
    writes_word,
    writes_tenth,
    writes_half,
    writes_all,
    writes_mixed,
    writes_word_then_all,
};

// True for the work of threads that take turns.
[[nodiscard]] constexpr bool runs_in_turns(Pattern pattern) noexcept {
    return pattern == Pattern::phase_work || pattern == Pattern::mix_work;
}

// True for the takes and the gives of a program of real size.
[[nodiscard]] constexpr bool replays_program(Pattern pattern) noexcept {
    return pattern == Pattern::program_resnet_same_size || pattern == Pattern::program_resnet_new_sizes
        || pattern == Pattern::program_gpt2_same_length || pattern == Pattern::program_gpt2_new_lengths
        || pattern == Pattern::program_bert_new_lengths;
}

// True for a program that writes a part of its blocks.
[[nodiscard]] constexpr bool writes_a_part(Pattern pattern) noexcept {
    return pattern == Pattern::writes_word || pattern == Pattern::writes_tenth || pattern == Pattern::writes_half
        || pattern == Pattern::writes_all || pattern == Pattern::writes_mixed
        || pattern == Pattern::writes_word_then_all;
}

// True for a pattern whose work has a runner of its own, with no count of the calls.
[[nodiscard]] constexpr bool has_own_runner(Pattern pattern) noexcept {
    return runs_in_turns(pattern) || replays_program(pattern) || writes_a_part(pattern);
}

// The most blocks that a cell holds.
inline constexpr std::size_t kMostHeld = 262144;

// The size of a small block of the patterns with two sizes.
inline constexpr std::size_t kSmallBytes = kKibibyte;

// The medians of the instructions of a cell.
enum class Medians : std::uint8_t {
    given,
    // Half of the calls take a slow path, so the median stands on the border of
    // two paths.  One slow call less moves it from one path to the other.  The
    // round holds each call, so the cell gives its round alone.
    left_out,
};

struct Cell final {
    Pattern pattern = Pattern::phase;
    Medians medians = Medians::given;
    // The count of the threads that do the work.
    std::uint8_t threads = 1;
    ::fixy::FixedArray<std::uint8_t, 5> pad{};
    ByteCount size{0};
    ByteCount total{0};
};

// The most cells of the table.
inline constexpr std::size_t kMostCells = 128;

using CellTable = ::fixy::FixedList<Cell, kMostCells>;

// The value, or the nearer end of the range from least to most.  An empty range
// gives least.
[[nodiscard]] constexpr std::size_t hold_between(std::size_t least, std::size_t value, std::size_t most) noexcept {
    return ::fixy::max(least, ::fixy::min(value, most));
}

namespace detail {

// The sizes of the cells of one pattern.
template <std::size_t Count>
using Sizes = ::fixy::FixedArray<std::size_t, Count>;

consteval void add_cell(CellTable& table, Pattern pattern, std::size_t size, std::size_t total,
                        Medians medians = Medians::given) {
    static_cast<void>(
        table.append(Cell{.pattern = pattern, .medians = medians, .size = ByteCount{size}, .total = ByteCount{total}})
            .expect("the table holds each of its cells"));
}

// A cell whose blocks hold at most 64 MiB, and are at least one and at most
// kMostHeld.  From 3 KiB to 4 KiB the bin of a thread refills at each second take.
consteval void add_fresh(CellTable& table, std::size_t size) {
    std::size_t const count = hold_between(1, 64 * kMebibyte / size, kMostHeld);
    bool const is_on_border = size >= 3 * kKibibyte && size <= 4 * kKibibyte;
    add_cell(table, Pattern::fresh, size, ::fixy::strict_mul(size, count),
             is_on_border ? Medians::left_out : Medians::given);
}

consteval void add_slot_sizes(CellTable& table) {
    for (std::size_t size = 16; size <= 128; size += 16)
        add_fresh(table, size);
    for (std::size_t power = 128; power < 2 * kMebibyte; power *= 2) {
        for (std::size_t step = 1; step <= 4; ++step)
            add_fresh(table, power + power / 4 * step);
    }
    add_fresh(table, 4 * kMebibyte);
}

// The cells of one block, whose total is the size.
consteval void add_pairs(CellTable& table) {
    // A block of more than 2 MiB is a span and no slot, and no list of free spans
    // keeps a span of more than 1 GiB.
    for (std::size_t const size : Sizes<8>{kKibibyte, 32 * kKibibyte, kMebibyte, 2 * kMebibyte, 2 * kMebibyte + 1,
                                           64 * kMebibyte, kGibibyte, kGibibyte + 1})
        add_cell(table, Pattern::pair, size, size);
    for (std::size_t const size : Sizes<4>{64, kKibibyte, kMebibyte, 4 * kMebibyte})
        add_cell(table, Pattern::pair_zeroed, size, size);
    // A block of a quarter of its alignment.
    add_cell(table, Pattern::pair_aligned_64, 16, 16);
    add_cell(table, Pattern::pair_aligned_4096, kKibibyte, kKibibyte);
    add_cell(table, Pattern::pair_aligned_2097152, 512 * kKibibyte, 512 * kKibibyte);
}

// A cell whose blocks stand together: 256 MiB, or kMostHeld blocks when those
// hold less.
consteval void add_standing(CellTable& table, Pattern pattern, std::size_t size) {
    add_cell(table, pattern, size, ::fixy::min(256 * kMebibyte, ::fixy::strict_mul(size, kMostHeld)));
}

consteval void add_sizes_that_change(CellTable& table) {
    for (std::size_t const size :
         Sizes<6>{64, kKibibyte, 16 * kKibibyte, 256 * kKibibyte, 4 * kMebibyte, 64 * kMebibyte})
        add_standing(table, Pattern::phase, size);
    for (std::size_t const size : Sizes<2>{64 * kKibibyte, 4 * kMebibyte}) {
        add_standing(table, Pattern::small_first, size);
        add_standing(table, Pattern::small_last, size);
        add_standing(table, Pattern::survivors, size);
    }
    for (std::size_t const size : Sizes<3>{16 * kKibibyte, kMebibyte, 8 * kMebibyte})
        add_standing(table, Pattern::three_sizes, size);
    for (std::size_t const size : Sizes<3>{64 * kKibibyte, kMebibyte, 16 * kMebibyte})
        add_standing(table, Pattern::rolling, size);
    // The old block and the new block of the last step live together: a third
    // and two thirds of the total.
    add_cell(table, Pattern::doubling, 4 * kKibibyte, 192 * kMebibyte);
    add_standing(table, Pattern::mix, 8 * kMebibyte);
    add_standing(table, Pattern::arena, 4 * kKibibyte);
    // The free memory of a program that rests: slots, spans, and both.
    for (std::size_t const size : Sizes<2>{256 * kKibibyte, 4 * kMebibyte})
        add_standing(table, Pattern::phase_rest, size);
    add_standing(table, Pattern::mix_rest, 8 * kMebibyte);
}

// The cells of a free of all blocks by threads that go on with their work.
consteval void add_working_threads(CellTable& table) {
    auto const add = [&table](Pattern pattern, std::size_t size, std::uint8_t threads) {
        static_cast<void>(table
                              .append(Cell{.pattern = pattern,
                                           .threads = threads,
                                           .size = ByteCount{size},
                                           .total = ByteCount{256 * kMebibyte}})
                              .expect("the table holds each of its cells"));
    };
    for (std::uint8_t const threads : ::fixy::FixedArray<std::uint8_t, 2>{1, 8}) {
        add(Pattern::phase_work, kKibibyte, threads);
        add(Pattern::phase_work, 256 * kKibibyte, threads);
        add(Pattern::mix_work, 8 * kMebibyte, threads);
    }
}

// The programs of real size.  The program ends when the table of its takes gives
// another total.
consteval void add_programs(CellTable& table) {
    add_cell(table, Pattern::program_resnet_same_size, 102760448, 2862743552);
    add_cell(table, Pattern::program_resnet_new_sizes, 134217728, 3632070656);
    add_cell(table, Pattern::program_gpt2_same_length, 411705344, 5831137280);
    add_cell(table, Pattern::program_gpt2_new_lengths, 696360992, 9240123008);
    add_cell(table, Pattern::program_bert_new_lengths, 326432256, 924773376);
}

// The same takes and gives with six ways to write the blocks.
consteval void add_writers(CellTable& table) {
    for (Pattern const pattern :
         ::fixy::FixedArray<Pattern, 6>{Pattern::writes_word, Pattern::writes_tenth, Pattern::writes_half,
                                        Pattern::writes_all, Pattern::writes_mixed, Pattern::writes_word_then_all})
        add_cell(table, pattern, 64 * kMebibyte, 256 * kMebibyte);
}

[[nodiscard]] consteval CellTable make_cells() {
    CellTable table{};
    add_cell(table, Pattern::start_root, 16, 16);
    add_slot_sizes(table);
    add_pairs(table);
    add_sizes_that_change(table);
    add_working_threads(table);
    add_programs(table);
    add_writers(table);
    return table;
}

}  // namespace detail

// Each cell of the bench.
inline constexpr CellTable kCells = detail::make_cells();

// The text of the name of a cell, and of a part of it.
using CellName = ::fixy::FixedText<96>;

namespace detail {

// Adds a count of bytes in the largest unit that divides it.
inline void add_bytes(CellName& name, ByteCount bytes) noexcept {
    struct Unit {
        std::size_t bytes = 1;
        ::fixy::TextView text{};
    };
    ::fixy::FixedArray<Unit, 4> const units{Unit{kGibibyte, "GiB"}, Unit{kMebibyte, "MiB"}, Unit{kKibibyte, "KiB"},
                                            Unit{1, "B"}};
    for (Unit const& unit : units) {
        if (bytes.raw() % unit.bytes != 0) continue;
        ::fixy::FixedText<32> text{};
        name.append(::fixy::format(text, "/{}{}", bytes.raw() / unit.bytes, unit.text).expect("a count fits its text"))
            .expect("the name of a cell fits its text");
        return;
    }
}

}  // namespace detail

// The family of a cell: the name of its pattern.
[[nodiscard]] inline CellName family_of(Cell const& cell) noexcept {
    CellName family{};
    for (char const character : ::fixy::enum_name_text(cell.pattern))
        family.append(character == '_' ? '-' : character).expect("the name of a cell fits its text");
    return family;
}

// The name of a cell.  Complexity: linear in the characters of the name.
[[nodiscard]] inline CellName name_of(Cell const& cell) noexcept {
    CellName name = family_of(cell);
    detail::add_bytes(name, cell.size);
    detail::add_bytes(name, cell.total);
    ::fixy::FixedText<8> threads{};
    name.append(::fixy::format(threads, "/{}t", cell.threads).expect("a count fits its text"))
        .expect("the name of a cell fits its text");
    return name;
}

// The cell of a name, or no value.  Complexity: linear in the cells.
[[nodiscard]] inline ::fixy::Option<Cell> cell_named(::fixy::TextView wanted) noexcept {
    for (Cell const& cell : kCells) {
        CellName const name = name_of(cell);
        if (name.view() == wanted) return ::fixy::some(cell);
    }
    return ::fixy::none;
}

}  // namespace alloc_cells
