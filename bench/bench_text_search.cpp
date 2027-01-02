// The search of a character and of a text in a text (find of foundation/core/Algorithms.h),
// beside memchr and memmem of glibc.
//
// Rows
//   character     the text holds the character one time, at its end
//   text of 7     the text holds the needle one time, at its end, and its two ends nowhere else
//   first places  a text of 64 characters with the match at place 2, 8 or 16
//   no match      a short text that does not hold the needle
//   repeated      a text of one repeated character, and a needle of the same character with
//                 another one in its middle.  Both ends of the needle fit at each place, so
//                 find compares a half of the needle there.  glibc takes a linear search for
//                 such a needle, so a long one is a known gap (utils/known-gaps.txt)
//
// Each call is a function of its own that no caller takes in line.  Before the rows, the bench
// compares the two answers of each row, and it ends the process when they differ.

#include <fixy/Core.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Algorithms.h>
#include <foundation/effects/Effect.h>

#include "bench_harness.h"

#include <cstddef>
#include <cstdint>
#include <utility>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[glibc-search-rows]: the reference rows give the first character of a text to memchr and memmem of the C library")

extern "C" {
std::size_t bench_memory_glibc_find_byte(char const* text, std::size_t size, char byte) noexcept;
std::size_t bench_memory_glibc_find_text(char const* text, std::size_t size, char const* needle,
                                         std::size_t needle_size) noexcept;
}

namespace {

[[nodiscard, gnu::noinline]] std::size_t find_glibc(::fixy::TextView text, ::fixy::TextView needle) noexcept {
    char const* const first = __builtin_addressof(*text.begin());
    char const* const wanted = __builtin_addressof(*needle.begin());
    if (needle.size() == 1) return bench_memory_glibc_find_byte(first, text.size(), *wanted);
    return bench_memory_glibc_find_text(first, text.size(), wanted, needle.size());
}

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

[[nodiscard, gnu::noinline]] std::size_t find_ours(::fixy::TextView text, ::fixy::TextView needle) noexcept {
    return ::fixy::find(text, needle).value_or(text.size());
}
[[nodiscard, gnu::noinline]] std::size_t find_ours(::fixy::TextView text, char character) noexcept {
    return ::fixy::find(text, character).value_or(text.size());
}

constexpr std::size_t kLongest = 65536;
constexpr std::size_t kLongestNeedle = 2000;
using Text = ::fixy::FixedText<kLongest>;
using Needle = ::fixy::FixedText<kLongestNeedle>;
using RowReports = ::fixy::FixedList<bench::Report, 64>;

void fill(auto& text, std::size_t size, char character) noexcept {
    while (text.size() < size)
        static_cast<void>(text.append(character));
}

// The settings of a row.  One call over the longest text takes up to some milliseconds, so its
// row has fewer samples and a bound of its time.
[[nodiscard]] bench::Run settings_of(bench::RunName const& name, ::fixy::TextView text) {
    bench::Run run{name};
    if (text.size() < kLongest) return run;
    return std::move(run).batch(1).samples(1000).warmup(10).max_wall_ms(1000);
}

void report_row(RowReports& reports, bench::RunName const& name, ::fixy::TextView text, ::fixy::TextView needle) {
    ::fixy::TextView const row = name.view();
    bool const is_character = needle.size() == 1;
    char const character = *needle.begin();
    std::size_t const answer = is_character ? find_ours(text, character) : find_ours(text, needle);
    if (answer != find_glibc(text, needle)) ::fixy::fatal("bench_text_search: the row \"{}\" has two answers", row);
    auto const keep = [&reports](bench::Report report) noexcept {
        report.print_text();
        bench::add_report(reports, std::move(report));
    };
    if (is_character) {
        keep(settings_of(bench::format_name("{}, find", row), text).measure([&text, character]() noexcept {
            bench::do_not_optimize(text);
            bench::do_not_optimize(find_ours(text, character));
        }));
    } else {
        keep(settings_of(bench::format_name("{}, find", row), text).measure([&text, &needle]() noexcept {
            bench::do_not_optimize(text);
            bench::do_not_optimize(find_ours(text, needle));
        }));
    }
    keep(settings_of(bench::format_name("{}, glibc", row), text).measure([&text, &needle]() noexcept {
        bench::do_not_optimize(text);
        bench::do_not_optimize(find_glibc(text, needle));
    }));
}

}  // namespace

int main() {
    bench::print_system_info();
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::fixy::Box<RowReports> kept = ::fixy::mint_box<RowReports>(alloc);
    RowReports& reports = *kept;
    constexpr ::fixy::TextView seven{"State:#"};
    for (std::size_t const size : ::fixy::FixedArray<std::size_t, 5>{16, 32, 128, 1024, kLongest}) {
        ::fixy::Box<Text> text = ::fixy::mint_box<Text>(alloc);
        fill(*text, size - seven.size(), 'a');
        static_cast<void>(text->append(seven));
        report_row(reports, bench::format_name("character, {} B", size), text->view(), "#");
        report_row(reports, bench::format_name("text of 7, {} B", size), text->view(), seven);
    }
    for (std::size_t const place : ::fixy::FixedArray<std::size_t, 3>{2, 8, 16}) {
        ::fixy::FixedText<64> text{};
        fill(text, place - 1, 'a');
        static_cast<void>(text.append(seven));
        fill(text, 64, 'a');
        report_row(reports, bench::format_name("first places, character at {}", place), text.view(), "S");
        report_row(reports, bench::format_name("first places, text of 7 at {}", place), text.view(), seven);
    }
    for (std::size_t const size : ::fixy::FixedArray<std::size_t, 2>{8, 20}) {
        ::fixy::FixedText<32> text{};
        fill(text, size, 'a');
        report_row(reports, bench::format_name("no match, character, {} B", size), text.view(), "#");
        report_row(reports, bench::format_name("no match, text of 7, {} B", size), text.view(), seven);
    }
    ::fixy::Box<Text> repeated = ::fixy::mint_box<Text>(alloc);
    fill(*repeated, kLongest, 'a');
    for (std::size_t const needle_size : ::fixy::FixedArray<std::size_t, 3>{7, 200, kLongestNeedle}) {
        ::fixy::Box<Needle> needle = ::fixy::mint_box<Needle>(alloc);
        fill(*needle, needle_size / 2, 'a');
        static_cast<void>(needle->append('b'));
        fill(*needle, needle_size, 'a');
        report_row(reports, bench::format_name("repeated, needle of {}, {} B", needle_size, kLongest), repeated->view(),
                   needle->view());
    }
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
