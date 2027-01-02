// The speed of a loop over some long arrays that live together, which the starts of their blocks decide.
//
// The first cache of AMD finds the way of a line by a tag that it folds from the bits 12 to 27 of the address (the places
// of spans of foundation/os/PageSource.h).  When two arrays start at equal places of 256 MiB, the lines at each offset have
// one tag, and each read of one array ends the line of the other one.  A loop over such arrays then takes up to two times as
// long.  No count of the allocator shows that, and no time of a take does.
//
// Rows
//   sum of 3 arrays of 256 MiB, 16 KiB of each
//                    the sum of the words at each place of three full arrays, for their first 16 KiB, which stay in the
//                    first cache
//   sum of 3 arrays of 256 MiB, 4 MiB of each
//                    the same for 4 MiB, which come from the last cache
//   sum of 3 arrays of 128 MiB, 16 KiB of each
//                    a start modulo 256 MiB comes back at the third array of this size
//   read of 8 blocks of 8 MiB, one page of each
//                    the program writes one page of each block.  Its blocks get rooms of 128 MiB
//                    (the slots of foundation/alloc/LargeSpace.h).  The loop reads each line of these pages
//   Each time is the one of a whole pass.
//
// Command
//   python3 utils/bin/loop bench bench_alloc_arrays

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/AlignedBytes.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"
#include "unwritten_words.h"

namespace {

constexpr ::fixy::TestRunnerCtx kCtx{::foundation::effects::testing::test()};

constexpr std::size_t kKibibyte = std::size_t{1} << 10;
constexpr std::size_t kMebibyte = std::size_t{1} << 20;

using Word = std::uint64_t;
using Array = ::fixy::HeapArray<Word>;
using Block = bench_blocks::Unwritten;
using Reports = ::fixy::FixedList<bench::Report, 4>;
template <std::size_t Bytes>
using Part = ::fixy::View<Word const, Bytes / sizeof(Word)>;

void keep_row(Reports& reports, ::fixy::TextView name, bench::Report report) noexcept {
    auto const nanoseconds = [](double value) noexcept {
        return ::fixy::saturating_narrow<std::uint64_t>(value + 0.5);
    };
    bench::print("  {}  p50={} ns  p99={} ns  max={} ns\n", name, nanoseconds(report.pct.p50),
                 nanoseconds(report.pct.p99), nanoseconds(report.pct.max));
    bench::add_report(reports, std::move(report));
}

// An array of the bytes, and the program writes each word of it.
[[nodiscard]] Array make_array(std::size_t bytes, Word word) noexcept {
    return ::fixy::mint_heap_array(
        kCtx.cap().alloc, ::fixy::HeapCount<Word>::check(bytes / sizeof(Word)).expect("an array has some words"), word);
}

template <std::size_t Bytes>
[[nodiscard, gnu::noinline, gnu::hot]] Word sum_parts(Part<Bytes> one, Part<Bytes> two, Part<Bytes> three) noexcept {
    constexpr std::size_t kWords = Bytes / sizeof(Word);
    Word sum = 0;
    for (::fixy::Index<kWords> const at : ::fixy::IndexRange<kWords>{})
        sum += one.at(at) + two.at(at) + three.at(at);
    return sum;
}

// The sum over the first bytes of three arrays of one size.
template <std::size_t Bytes>
void run_sum(Reports& reports, ::fixy::TextView name, std::size_t batch, std::size_t samples, Array const& one,
             Array const& two, Array const& three) {
    constexpr std::size_t kWords = Bytes / sizeof(Word);
    Part<Bytes> const first = one.view().window<kWords>(0).expect("an array is longer than its first part");
    Part<Bytes> const second = two.view().window<kWords>(0).expect("an array is longer than its first part");
    Part<Bytes> const third = three.view().window<kWords>(0).expect("an array is longer than its first part");
    auto const pass = [first, second, third]() noexcept {
        // Each pass reads the arrays again.
        bench::clobber_memory();
        Word sum = sum_parts<Bytes>(first, second, third);
        bench::do_not_optimize(sum);
    };
    keep_row(reports, name, bench::Run{bench::name_of(name)}.batch(batch).samples(samples).measure(pass));
}

// Three arrays of one size that live together, as the operands of one operation do.
void run_arrays(Reports& reports) {
    {
        Array const one = make_array(256 * kMebibyte, 1);
        Array const two = make_array(256 * kMebibyte, 2);
        Array const three = make_array(256 * kMebibyte, 3);
        run_sum<16 * kKibibyte>(reports, "sum of 3 arrays of 256 MiB, 16 KiB of each", 16, 2000, one, two, three);
        run_sum<4 * kMebibyte>(reports, "sum of 3 arrays of 256 MiB, 4 MiB of each", 1, 300, one, two, three);
    }
    Array const one = make_array(128 * kMebibyte, 1);
    Array const two = make_array(128 * kMebibyte, 2);
    Array const three = make_array(128 * kMebibyte, 3);
    run_sum<16 * kKibibyte>(reports, "sum of 3 arrays of 128 MiB, 16 KiB of each", 16, 2000, one, two, three);
}

// A block of which the program writes one page.
[[nodiscard]] Block make_empty_block() noexcept {
    Block block = ::foundation::mint_aligned_bytes(
        kCtx.cap().alloc,
        ::fixy::BlockBytes<bench_blocks::kNatural>::check(8 * kMebibyte).expect("8 MiB is the size of a block"));
    bench_blocks::write_words(block, 4 * kKibibyte, sizeof(Word));
    return block;
}

void run_empty_blocks(Reports& reports) {
    // The allocator asks seldom which part of its blocks a program writes, so it learns that from some hundred blocks.
    constexpr int kRoundsOfHabit = 300;
    constexpr std::size_t kLive = 8;
    constexpr std::size_t kPage = 4 * kKibibyte;
    constexpr std::size_t kLineBytes = 64;
    bench_blocks::check_address();
    for (int round = 0; round < kRoundsOfHabit; ++round)
        static_cast<void>(make_empty_block());
    ::fixy::FixedList<Block, kLive> blocks{};
    for (std::size_t count = 0; count < kLive; ++count)
        static_cast<void>(blocks.append(make_empty_block()).expect("the list holds each block"));
    auto const pass = [&blocks]() noexcept {
        bench::clobber_memory();
        Word sum = 0;
        for (std::size_t at = 0; at < kPage; at += kLineBytes)
            for (Block const& block : blocks)
                sum += bench_blocks::read_word(block, at);
        bench::do_not_optimize(sum);
    };
    ::fixy::TextView const name{"read of 8 blocks of 8 MiB, one page of each"};
    keep_row(reports, name, bench::Run{bench::name_of(name)}.batch(16).samples(2000).measure(pass));
}

int run_bench() {
    bench::elevate_priority();
    bench::print("=== alloc_arrays: one pass over some long blocks that live together\n");
    Reports reports{};
    run_empty_blocks(reports);
    run_arrays(reports);
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}

}  // namespace

int main() { return run_bench(); }
