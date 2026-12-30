#pragma once

// The random stream of one op of a region: a Philox4x32-10 stream
// (foundation/core/Philox.h) that the op keys and the global element index
// counts.  So the random value of an element does not change with the split
// of the work, the count of the workers or the order of the steals.
//
//   mint_random_stream(seed, region, op)
//                       the stream of the op of the region under the seed
//   stream.block(element, draw)
//                       the four words of the block draw of the element
//   stream.block(element)
//                       the first block of the element, its block 0
//   stream.word(element)
//                       the first word of the first block of the element
//
// Key
//   The key is 64 bits of a fold of the seed, the region and the op through
//   combine_ids of foundation/reflect/Mix.h, in that order.  It is the one key
//   of an op in the tree, so a draw and its replay read one stream.
//   The counter of a block holds the global index of its element in its two low
//   words, the number of the draw in its third word, and zero in its fourth.
//   A stream holds its key alone, so a copy of a stream is the same stream,
//   and a draw has no state: a block depends only on the key, the element and
//   the draw.
//
// Draws of one element
//   An element has 2^32 blocks of four words, one for each RandomDraw.  Under one
//   key, Philox gives each counter its own block, so no two blocks of a stream are
//   equal, and no element shares a block with another one.
//
//   An op that needs a fixed count of words for an element takes the draws from 0
//   up to that count.  A sampler whose data tells the count, such as a rejection
//   loop, counts its tries from the draw 0 of its element.  So the value of an
//   element does not depend on the tries of another element.  The loop states the
//   most tries that it makes, far below 2^32, and what it does after them.
//
//   The element after it is never a way to more words.  Its blocks are the values of
//   that element, so two elements would then get equal numbers.
//
// Doors
//   Each door takes a strong type of this header: RandomSeed, RandomRegion,
//   RandomOp, RandomElement and RandomDraw.  No door takes a worker index, a
//   seat, a grain, a shard or a raw word, so the index of the thread that runs a
//   draw cannot reach the key or the counter.  The generate of Philox4x32 takes
//   raw words, and it stays the primitive under the stream.

#include <foundation/ByteSeal.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Id.h>
#include <foundation/core/Philox.h>
#include <foundation/reflect/Mix.h>

#include <concepts>
#include <cstdint>

namespace foundation::core {

// The seed of a run, which the caller states.
struct RandomSeedTag final {};
using RandomSeed = Id<RandomSeedTag, std::uint64_t>;

// The identity of the region of the op, such as the content hash of a region
// of a compiled graph.
struct RandomRegionTag final {};
using RandomRegion = Id<RandomRegionTag, std::uint64_t>;

// The index of the op in its region.
struct RandomOpTag final {};
using RandomOp = Id<RandomOpTag, std::uint32_t>;

// The global index of an element of the output of the op, in the order of
// the elements of the op and not of a split of the work.
struct RandomElementTag final {};
using RandomElement = Id<RandomElementTag, std::uint64_t>;

// The number of a block of one element, from zero (the draws of one element).
struct RandomDrawTag final {};
using RandomDraw = Id<RandomDrawTag, std::uint32_t>;

// The three parts of the key of a stream, each of its own strong type.
template <class Seed, class Region, class Op>
concept RandomStreamKey =
    std::same_as<Seed, RandomSeed> && std::same_as<Region, RandomRegion> && std::same_as<Op, RandomOp>;

class RandomStream;

template <class Seed, class Region, class Op>
    requires RandomStreamKey<Seed, Region, Op>
[[nodiscard]] constexpr RandomStream mint_random_stream(Seed seed, Region region, Op op) noexcept;

// The stream of one op of a region (the key).  Only mint_random_stream builds
// one.
class RandomStream final {
public:
    // The block of ten rounds of the counter of the element and the draw.
    // Complexity: one Philox block, about one hundred integer instructions.
    [[nodiscard]] constexpr Philox4x32::Counter block(RandomElement element, RandomDraw draw) const noexcept {
        return Philox4x32::generate(
            Philox4x32::Counter{wrapping_narrow<std::uint32_t>(element.raw()),
                                wrapping_narrow<std::uint32_t>(element.raw() >> 32), draw.raw(), 0u},
            Philox4x32::Key{wrapping_narrow<std::uint32_t>(key_), wrapping_narrow<std::uint32_t>(key_ >> 32)});
    }

    // The first block of the element.
    [[nodiscard]] constexpr Philox4x32::Counter block(RandomElement element) const noexcept {
        return block(element, RandomDraw{0});
    }

    // The first word of the first block of the element.
    [[nodiscard]] constexpr std::uint32_t word(RandomElement element) const noexcept {
        Philox4x32::Counter const drawn = block(element);
        return drawn.at(index<0>());
    }

    // The key of the stream, for a test that pins the fold.
    [[nodiscard]] constexpr std::uint64_t key() const noexcept { return key_; }

private:
    template <class Seed, class Region, class Op>
        requires RandomStreamKey<Seed, Region, Op>
    friend constexpr RandomStream mint_random_stream(Seed seed, Region region, Op op) noexcept;

    constexpr explicit RandomStream(std::uint64_t key) noexcept : key_{key} {}

    std::uint64_t key_ = 0;
    // The seal refuses each byte route, so only the mint builds a stream.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The fold starts at the golden ratio, so a seed, a region and an op of zero
// give a key other than zero.  Complexity: three mixes of 64 bits.
template <class Seed, class Region, class Op>
    requires RandomStreamKey<Seed, Region, Op>
constexpr RandomStream mint_random_stream(Seed seed, Region region, Op op) noexcept {
    std::uint64_t key = ::foundation::reflect::combine_ids(0x9E3779B97F4A7C15ULL, seed.raw());
    key = ::foundation::reflect::combine_ids(key, region.raw());
    key = ::foundation::reflect::combine_ids(key, std::uint64_t{op.raw()});
    return RandomStream{key};
}

}  // namespace foundation::core
