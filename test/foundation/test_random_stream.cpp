// Tests of the random stream of one op of a region
// (foundation/core/RandomStream.h).
//
// The key folds the seed, the region and the op, and the golden values pin
// the fold and the first words of two blocks, so a change of the fold breaks
// the test before it breaks the replay of earlier state.  A change of one part
// of the key gives another key.  A block is the Philox block of the element
// under the key.  A parallel random kernel writes word(element) into the slot
// of each element on 1, 2, 4 and 64 workers of a pool, and each count gives
// the bits of the serial kernel.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/RandomStream.h>
#include <foundation/core/Reduce.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
namespace core = ::foundation::core;
namespace cc = ::fixy::concurrent;

constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};

using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

constexpr std::size_t kMostWorkers = 64;
using Worker = cc::PoolWorker<kMostWorkers, 0>;

[[nodiscard]] constexpr core::RandomStream golden_stream() noexcept {
    return core::mint_random_stream(core::RandomSeed{0x5EED}, core::RandomRegion{0xC0FFEE}, core::RandomOp{7});
}

// The key and the first words of two blocks of one stream.
void test_the_golden_stream() {
    core::RandomStream const stream = golden_stream();
    core::Philox4x32::Counter const first = stream.block(core::RandomElement{0});
    core::Philox4x32::Counter const far = stream.block(core::RandomElement{123456789});
    CRUCIBLE_FATAL_INVARIANT(stream.key() == 0x671D7ED24F079AC1ULL);
    CRUCIBLE_FATAL_INVARIANT(first.at(core::index<0>()) == 0x0937BB79u && first.at(core::index<1>()) == 0xE09972A7u
                             && first.at(core::index<2>()) == 0x2451E732u && first.at(core::index<3>()) == 0x159400C4u);
    CRUCIBLE_FATAL_INVARIANT(far.at(core::index<0>()) == 0x6C54A71Du && far.at(core::index<3>()) == 0x09B60128u);
    CRUCIBLE_FATAL_INVARIANT(stream.word(core::RandomElement{0}) == 0x0937BB79u);
    ::fixy::check::pass(kTestRunner, "  the key and two blocks of a stream keep their golden bits\n");
}

// True when the block draw of the element starts with first and ends with last.
[[nodiscard]] bool has_ends(std::uint64_t element, std::uint32_t draw, std::uint32_t first,
                            std::uint32_t last) noexcept {
    core::Philox4x32::Counter const drawn = golden_stream().block(core::RandomElement{element}, core::RandomDraw{draw});
    return drawn.at(core::index<0>()) == first && drawn.at(core::index<3>()) == last;
}

// The draw 0 of an element is its first block.  Each later draw is a block of its
// own, and it is not the block of the element after it.  The golden words come from a
// model apart from this code.
void test_the_draws_of_one_element() {
    CRUCIBLE_FATAL_INVARIANT(has_ends(0, 0, 0x0937BB79u, 0x159400C4u));
    CRUCIBLE_FATAL_INVARIANT(has_ends(0, 1, 0xCCBE0F20u, 0xEE60D4C8u));
    CRUCIBLE_FATAL_INVARIANT(has_ends(1, 0, 0x3E84FE63u, 0x3B127077u));
    CRUCIBLE_FATAL_INVARIANT(has_ends(123456789, 1, 0xE6F196F5u, 0xC848040Au));
    CRUCIBLE_FATAL_INVARIANT(has_ends(123456789, 0xFFFFFFFFu, 0xA35ED9DEu, 0x36424904u));
    core::RandomElement const far{123456789};
    CRUCIBLE_FATAL_INVARIANT(golden_stream().block(far) == golden_stream().block(far, core::RandomDraw{0}));
    ::fixy::check::pass(kTestRunner, "  each draw of an element is a block of its own\n");
}

// No two of the first 32 draws of 34 elements are one block.  The elements are neighbours,
// also over the step from the low word of the counter to its second word.
void test_neighbours_share_no_block() {
    constexpr std::size_t kNeighbours = 34;
    constexpr std::size_t kDraws = 32;
    constexpr std::uint64_t kLastOfLowWord = 0xFFFFFFFFu;
    ::fixy::FixedList<core::Philox4x32::Counter, kNeighbours * kDraws> blocks{};
    for (std::uint64_t neighbour = 0; neighbour < kNeighbours; ++neighbour) {
        std::uint64_t const element = neighbour < 32 ? neighbour : kLastOfLowWord + (neighbour - 32);
        for (std::uint32_t draw = 0; draw < kDraws; ++draw) {
            core::Philox4x32::Counter const drawn =
                golden_stream().block(core::RandomElement{element}, core::RandomDraw{draw});
            for (core::Philox4x32::Counter const& earlier : blocks) {
                CRUCIBLE_FATAL_INVARIANT(earlier != drawn);
            }
            CRUCIBLE_FATAL_INVARIANT(blocks.append(drawn).is_ok());
        }
    }
    ::fixy::check::pass(kTestRunner, "  neighbour elements share no block over {} draws\n", kDraws);
}

// A change of the seed, the region or the op gives another key, and a stream
// of zero parts has a key other than zero.
void test_each_part_moves_the_key() {
    std::uint64_t const key = golden_stream().key();
    std::uint64_t const by_seed =
        core::mint_random_stream(core::RandomSeed{0x5EEE}, core::RandomRegion{0xC0FFEE}, core::RandomOp{7}).key();
    std::uint64_t const by_region =
        core::mint_random_stream(core::RandomSeed{0x5EED}, core::RandomRegion{0xC0FFEF}, core::RandomOp{7}).key();
    std::uint64_t const by_op =
        core::mint_random_stream(core::RandomSeed{0x5EED}, core::RandomRegion{0xC0FFEE}, core::RandomOp{8}).key();
    std::uint64_t const zero =
        core::mint_random_stream(core::RandomSeed{0}, core::RandomRegion{0}, core::RandomOp{0}).key();
    CRUCIBLE_FATAL_INVARIANT(by_seed != key && by_region != key && by_op != key && zero != 0);
    core::Philox4x32::Counter const direct = core::Philox4x32::generate(std::uint64_t{5}, key);
    CRUCIBLE_FATAL_INVARIANT(golden_stream().word(core::RandomElement{5}) == direct.at(core::index<0>()));
    ::fixy::check::pass(kTestRunner, "  each part of the key moves the key\n");
}

constexpr std::size_t kElements = 20000;

// The words of a random kernel over kElements elements on a pool of count
// workers: grain g writes word(g) into slot g.
[[nodiscard]] std::uint64_t kernel_digest_of_pool(std::size_t count) noexcept {
    cc::WorkerPlan<kMostWorkers> const plan = cc::WorkerPlan<kMostWorkers>::flat(
        cc::WorkerCount{::fixy::narrow<std::uint32_t>(count).expect("a count of at most 64")});
    ::fixy::FixedArray<core::Atomic<std::uint32_t>, kElements> slots{};
    core::RandomStream const stream = golden_stream();
    bool const is_complete =
        cc::run_worker_pool<kMostWorkers>(
            PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, plan,
            [&slots, stream](Worker& caller) noexcept {
                cc::TaskScope scope{};
                auto const draw = [&slots, stream](Worker& /*worker*/, core::GrainId grain) noexcept {
                    std::uint32_t const word = stream.word(core::RandomElement{grain.raw()});
                    slots.with_element(
                        ::fixy::Index<kElements>::check(grain.raw()).expect("a grain of the plan"),
                        [word](core::Atomic<std::uint32_t>& slot) noexcept { slot.store_release(word); });
                };
                return caller.for_each_grain(scope, core::GrainPlan<1>{::fixy::ElementCount{kElements}}, draw).is_ok();
            })
            .expect("the test starts the workers of the pool");
    CRUCIBLE_FATAL_INVARIANT(is_complete);
    std::uint64_t digest = 0xCBF29CE484222325ULL;
    for (::fixy::Index<kElements> const at : core::IndexRange<kElements>{}) {
        digest = (digest ^ slots.at(at).load_acquire()) * 0x00000100000001B3ULL;
    }
    return digest;
}

// The serial kernel: word(e) for each element in order.
[[nodiscard]] std::uint64_t serial_kernel_digest() noexcept {
    core::RandomStream const stream = golden_stream();
    std::uint64_t digest = 0xCBF29CE484222325ULL;
    for (std::uint64_t element = 0; element < kElements; ++element) {
        digest = (digest ^ stream.word(core::RandomElement{element})) * 0x00000100000001B3ULL;
    }
    return digest;
}

void test_a_parallel_kernel_gives_the_serial_bits() {
    std::uint64_t const serial = serial_kernel_digest();
    for (std::size_t const count : ::fixy::FixedArray<std::size_t, 4>{1u, 2u, 4u, 64u}) {
        CRUCIBLE_FATAL_INVARIANT(kernel_digest_of_pool(count) == serial);
    }
    ::fixy::check::pass(kTestRunner, "  a random kernel of {} elements gives the serial bits on 1 to 64 workers\n",
                        kElements);
}

}  // namespace

int main() {
    ::fixy::check::pass(kTestRunner, "test_random_stream:\n");
    test_the_golden_stream();
    test_the_draws_of_one_element();
    test_neighbours_share_no_block();
    test_each_part_moves_the_key();
    test_a_parallel_kernel_gives_the_serial_bits();
    ::fixy::check::pass(kTestRunner, "test_random_stream: ALL PASSED\n");
    return 0;
}
