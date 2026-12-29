#pragma once

// The walk of the subnormal inputs of log(double) whose logarithm is close to a
// midpoint of two doubles (`bench_fp_sweep midpoints CHUNK < log.wc`).
//
// Such an input is x = m 2^-1074 with 1 <= m < 2^52.  log(x) is between -745 and
// -708, so the doubles next to it are 2^-43 apart.  With t(m) = 2^43 (1074 ln2 -
// ln m), the midpoints are the t = n + 1/2 for each integer n, the place.  Each m
// has one nearest midpoint, the one of the place n = floor(t(m)), and its
// distance |t(m) - n - 1/2| is in units of the last place of log(x).  The walk
// finds each m with a distance below 2^-40.
//
// Inputs below 2^42: the walk computes t(m) for each m
//   One block takes t(m0 + j) from t(m0), for j < 2^14 and j <= m0 / 2^16.  With
//   q = j / m0, it is t(m0) - 2^43 (q - q^2/2 + q^3/3 - q^4/4 + q^5/5) modulo 1.
//   The errors: 2^-65 for t(m0), 2^-65 j for the factor of j, 2^-65 j^2 <= 2^-37
//   for the factor of j^2, 2^-53 for the double that holds the last three terms,
//   and 2^43 q^6 / 6 < 2^-55 for the rest of the series.  The sum is below 2^-36.
//   The filter keeps each m within 2^-30 of a midpoint, so it loses none within
//   2^-40.  The blocks follow each other with no gap, and so do the chunks.
//
// Inputs from 2^42 on: the walk visits each place
//   There are fewer places than inputs.  The input of the midpoint n + 1/2 is the
//   real number M(n) = 2^1074 exp(-(n + 1/2) 2^-43) < 2^52.  An m with a distance
//   d to it has |m - M(n)| <= 2^52 2^-43 d (1 + 2^-43), so d < 2^-40 gives less
//   than 2^-30.99.  One block takes M(n0 + j) from M(n0), for j < 2^14.  With
//   h = 2^-43, it is M(n0) (1 - j h + j^2 h^2 / 2) modulo 1.  The errors: 2^-65
//   for M(n0), 2^-65 j for the factor of j, 2^-65 j^2 <= 2^-37 for the factor of
//   j^2, and 2^52 (j h)^3 / 6 < 2^-37.5 for the rest of the series.  The sum is
//   below 2^-36.  The filter keeps each place whose M(n) is within 2^-30 of an
//   integer, so it loses no m within 2^-40.  No input is between two midpoints
//   unseen, because the walk visits the nearest midpoint of each m.
//   The places run from one before that of 2^52 to one after that of 2^42, with
//   no gap and no seam at a power of 2.
//
// MPFR decides each kept input or place at 256 bits.
//
// Chunks
//   A chunk has 2^36 inputs or 2^36 places, and the last one has the rest.  A run
//   takes one chunk, and its last line gives the range, the count and the finds.
//   So a stopped walk goes on with the chunks that have no such line, and the
//   sum of the counts shows that no chunk is absent.
//   Each run compares its finds with the list on standard input, the list log.wc
//   of the pinned CORE-MATH, a search with BaCSeL.  The inputs of the chunk
//   within 2^-48 units of a midpoint must be the same in both.  Most chunks have
//   no such input and prove nothing alone.  The whole walk has 26, and none of
//   them is below 2^42.
//   All chunks, with 32 processes and about 10 CPU hours:
//     seq 0 951 | xargs -P 32 -I {} sh -c 'bench_fp_sweep midpoints {} < log.wc'

#include <fixy/Core.h>
#include <fixy/fp/Log.h>

#include "fp_sweep_oracles.h"

#include <cstdint>

namespace fp_sweep::midpoints {

inline constexpr std::uint64_t kBlock = std::uint64_t{1} << 14;
inline constexpr std::uint64_t kChunk = std::uint64_t{1} << 36;
// The first input that the walk of the places takes, and the end of the inputs.
inline constexpr std::uint64_t kFirstOfPlaces = std::uint64_t{1} << 42;
inline constexpr std::uint64_t kEndOfInputs = std::uint64_t{1} << 52;
inline constexpr std::uint64_t kInputChunks = kFirstOfPlaces / kChunk;
// 2^-30 in units of 2^-64.
inline constexpr std::uint64_t kFilter = std::uint64_t{1} << 34;
// The distances that a run writes, and those that it compares with the list.
inline constexpr double kWrittenDistance = 0x1p-44;
inline constexpr double kListedDistance = 0x1p-48;

// A range of inputs or places.
struct Range {
    std::uint64_t first = 0;
    std::uint64_t count = 0;
};

using Inputs = ::fixy::FixedList<std::uint64_t, 64>;

// The places of the inputs from 2^42 on, with one more at each end.
[[nodiscard]] inline Range all_places() noexcept {
    std::uint64_t const first = midpoint_near_input(kEndOfInputs).place - 1;
    return Range{first, midpoint_near_input(kFirstOfPlaces).place + 2 - first};
}

[[nodiscard]] inline std::uint64_t chunk_count(Range places) noexcept {
    return kInputChunks + (places.count + kChunk - 1) / kChunk;
}

[[nodiscard]] inline std::uint64_t chunk_of(std::uint64_t input, Range places) noexcept {
    if (input < kFirstOfPlaces) return input / kChunk;
    return kInputChunks + (midpoint_near_input(input).place - places.first) / kChunk;
}

// The range of a chunk: inputs from 1 on, or places.
[[nodiscard]] inline Range range_of(std::uint64_t chunk, Range places) noexcept {
    if (chunk == 0) return Range{1, kChunk - 1};
    if (chunk < kInputChunks) return Range{chunk * kChunk, kChunk};
    std::uint64_t const start = (chunk - kInputChunks) * kChunk;
    return Range{places.first + start, ::fixy::min(kChunk, places.count - start)};
}

// The finds of a chunk.
struct Finds {
    std::uint64_t written = 0;
    Inputs close{};
};

// Decides an input with MPFR.
inline void note_input(std::uint64_t input, double distance, Finds& finds) noexcept {
    if (!(distance < kWrittenDistance)) return;
    ++finds.written;
    ::fixy::report(::fixy::Sink::Out, "  the input 0x{} is 2^{} units from a midpoint\n", ::fixy::Hex<16>{input},
                   ::fixy::Fixed<3>{::fixy::fp::log(distance) / 0x1.62e42fefa39efp-1});
    if (distance < kListedDistance) static_cast<void>(finds.close.append(input).expect("a chunk has few such inputs"));
}

// Whether a value modulo 1 is within the filter of a target, for some j below
// the count.  The loop has no branch, so the compiler makes it a vector loop.
template <class ValueOf>
[[nodiscard]] bool has_near(std::uint64_t count, std::uint64_t target, ValueOf const& value_of) noexcept {
    std::uint64_t near = 0;
    for (std::uint64_t j = 0; j < count; ++j)
        near |= std::uint64_t{value_of(j) - target + kFilter < 2 * kFilter};
    return near != 0;
}

inline void walk_places(Range range, Finds& finds) noexcept {
    for (std::uint64_t done = 0; done < range.count; done += kBlock) {
        std::uint64_t const place = range.first + done;
        std::uint64_t const count = ::fixy::min(kBlock, range.count - done);
        BlockStart const start = start_of_places(place);
        auto const value_of = [start](std::uint64_t j) noexcept {
            return start.value - j * start.first + j * j * start.second;
        };
        if (!has_near(count, 0, value_of)) continue;
        for (std::uint64_t j = 0; j < count; ++j) {
            if (value_of(j) + kFilter >= 2 * kFilter) continue;
            std::uint64_t const input = input_near_place(place + j);
            Midpoint const midpoint = midpoint_near_input(input);
            bool const is_of_walk = input >= kFirstOfPlaces && input < kEndOfInputs && midpoint.place == place + j;
            if (is_of_walk) note_input(input, midpoint.distance, finds);
        }
    }
}

inline void walk_inputs(Range range, Finds& finds) noexcept {
    std::uint64_t const end = range.first + range.count;
    for (std::uint64_t first = range.first; first < end;) {
        std::uint64_t const longest = ::fixy::min(kBlock, ::fixy::max(first >> 16, std::uint64_t{1}));
        std::uint64_t const count = ::fixy::min(longest, end - first);
        BlockStart const start = start_of_inputs(first);
        double const inverse = 1.0 / static_cast<double>(first);
        auto const value_of = [start, inverse](std::uint64_t j) noexcept {
            double const q = static_cast<double>(j) * inverse;
            // The last terms are below 2^-6, so the fraction of 1 + tail holds
            // them to 2^-53.
            double const tail = 0x1p43 * (q * q * q) * (0x1.5555555555555p-2 - q * (0.25 - q * 0.2));
            std::uint64_t const tail_word = ::fixy::bit_cast<std::uint64_t>(1.0 + tail) << 12;
            return start.value - j * start.first + j * j * start.second - tail_word;
        };
        constexpr std::uint64_t kHalf = std::uint64_t{1} << 63;
        if (has_near(count, kHalf, value_of)) {
            for (std::uint64_t j = 0; j < count; ++j) {
                if (value_of(j) - kHalf + kFilter < 2 * kFilter)
                    note_input(first + j, midpoint_near_input(first + j).distance, finds);
            }
        }
        first += count;
    }
}

[[nodiscard]] inline bool holds(Inputs const& inputs, std::uint64_t input) noexcept {
    for (std::uint64_t const held : inputs)
        if (held == input) return true;
    return false;
}

// The count of the inputs of one list that the other lacks, with a line for each.
[[nodiscard]] inline std::uint64_t count_absent(Inputs const& from, Inputs const& in, ::fixy::TextView where) noexcept {
    std::uint64_t absent = 0;
    for (std::uint64_t const input : from) {
        if (holds(in, input)) continue;
        ++absent;
        ::fixy::report(::fixy::Sink::Out, "  {} lacks the input 0x{}\n", where, ::fixy::Hex<16>{input});
    }
    return absent;
}

// Walks a chunk, and compares its finds with the inputs of the list in it.
[[nodiscard]] inline int sweep_chunk(std::uint64_t chunk, Range places, Inputs const& listed) noexcept {
    Range const range = range_of(chunk, places);
    bool const has_places = chunk >= kInputChunks;
    Finds finds{};
    if (has_places) {
        walk_places(range, finds);
    } else {
        walk_inputs(range, finds);
    }
    std::uint64_t const absent =
        count_absent(finds.close, listed, "the list") + count_absent(listed, finds.close, "the walk");
    ::fixy::report(::fixy::Sink::Out,
                   "bench_fp_sweep: midpoints of log, chunk {} of {}: {} from {}, count {}, {} within 2^-44 units, {} "
                   "within 2^-48, {} of the list, {}\n",
                   chunk, chunk_count(places), has_places ? ::fixy::TextView{"places"} : ::fixy::TextView{"inputs"},
                   range.first, range.count, finds.written, finds.close.size(), listed.size(),
                   absent == 0 ? ::fixy::TextView{"the same"} : ::fixy::TextView{"not the same"});
    return absent == 0 ? 0 : 1;
}

}  // namespace fp_sweep::midpoints
