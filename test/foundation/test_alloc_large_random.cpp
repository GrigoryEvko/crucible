// Threads that use the large blocks of the process in a drawn order (foundation/alloc/LargeBlocks.h).  The cases of a known
// order are in test_alloc_large_space.cpp and test_alloc_large_blocks.cpp.
//
//   - One thread begins with two free places of one list of the holes, and the one at the end of the space is the longer one.
//     The next block fits only there.  Then the thread takes and gives blocks whose counts share a list, with small blocks
//     between them.
//   - Two threads have many blocks of 2.1 to 2.5 MiB beside the purge.  So a step of the purge can stop at the end of a
//     space, and the next block then stands there.
//   - Eight threads have blocks of each size, and they give some of them to each other.  They take blocks as threads of
//     three nodes, with a zero in each byte or with old bytes, through the heap door and from the spaces.  Some blocks are
//     small, so the pages of free large blocks go to chunks.  Two of the threads fork again and again.  A block of the time
//     before the fork keeps its bytes in both processes, and the child takes, gives and purges blocks with threads of its
//     own.
//   - Each block has a pattern of its own.  Its owner reads the pattern before the block goes to a different thread or back,
//     so no two live blocks share a byte.  A zeroed block reads zero before the first write.
//   - Each period of the purge ends.
//   - At the end, no block is there, the records of the spaces are whole, and after the purge no page of a block stays.
//
// Each run has a process of its own, so its spaces start with no block.  Each program is a property.  So a run of ctest
// takes fixed seeds, and the search of the nightly entry takes more of them in each night (the plan of
// fixy/check/Property.h).

#include <foundation/alloc/LargeBlocks.h>
#include <foundation/alloc/LargeSpace.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/alloc/Purge.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <fixy/os/MemoryHelper.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/heap/LargeTesting.h>

#include "limited_child.h"
#include "philox_stream.h"
#include "property_main.h"
#include "smaps_record.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace fp = ::fixy::process;

using ::crucible::test::PhiloxStream;
using ::fixy::TestRunnerCtx;
using ::foundation::heap::RawHeap;
using ::foundation::heap::LargeTesting;

constexpr std::size_t kGranule = alloc::kGranuleBytes;
constexpr std::size_t kKiB = std::size_t{1} << 10;
constexpr std::size_t kMiB = std::size_t{1} << 20;
constexpr std::size_t kPageBytes = 4096;
constexpr std::size_t kLineBytes = 64;
constexpr std::size_t kLargestSlab = alloc::kLargestSlotBytes;

// The forks of a forker, and the steps of a period of the purge that ends.
constexpr std::size_t kForks = 3;
constexpr std::size_t kMostPurgeSteps = 200000;

// ThreadSanitizer starts no thread in the child of a process with more than one thread.
#if defined(__SANITIZE_THREAD__)
constexpr bool kChildStartsThreads = false;
#else
constexpr bool kChildStartsThreads = true;
#endif

[[nodiscard]] TestRunnerCtx context_of_test() noexcept { return TestRunnerCtx{::foundation::effects::testing::test()}; }
[[nodiscard]] ::fixy::BgLoadCtx context_of_threads() noexcept {
    return ::fixy::BgLoadCtx{::foundation::effects::testing::bg()};
}

// A block and the seed of its pattern.  No block has the address 0.
struct Block final {
    std::uint64_t first = 0;
    std::uint64_t bytes = 0;
    std::uint64_t seed = 0;

    [[nodiscard]] bool is_there() const noexcept { return first != 0; }
};

[[nodiscard]] std::uint64_t read_word(TestRunnerCtx const& test, std::uint64_t address) noexcept {
    return RawHeap::read_first_word(test.cap(), alloc::AddressWord{address});
}

// The word of the pattern at an offset, which is never zero.
[[nodiscard]] std::uint64_t word_of(Block const& block, std::uint64_t offset) noexcept {
    return ((block.seed ^ offset) * 0x9E3779B97F4A7C15U) | 1U;
}
// Calls the body with each offset that has a word of the pattern: the start of each page, a line inside of it, and the
// last word of the block.  Complexity: O(n) for n pages.
template <class Body>
void each_offset(Block const& block, Body const& body) noexcept {
    for (std::uint64_t page = 0; page < block.bytes; page += kPageBytes) {
        std::uint64_t const inside =
            page + (block.seed + page / kPageBytes) % (kPageBytes / kLineBytes) * kLineBytes + 8;
        body(page);
        if (inside < block.bytes) body(inside);
    }
    body(block.bytes - sizeof(std::uint64_t));
}
void write_pattern(TestRunnerCtx const& test, Block const& block) noexcept {
    each_offset(block, [&test, &block](std::uint64_t offset) noexcept {
        RawHeap::write_first_word(test.cap(), alloc::AddressWord{block.first + offset}, word_of(block, offset));
    });
}
void check_pattern(TestRunnerCtx const& test, Block const& block) noexcept {
    bool is_whole = true;
    each_offset(block, [&test, &block, &is_whole](std::uint64_t offset) noexcept {
        is_whole = is_whole && read_word(test, block.first + offset) == word_of(block, offset);
    });
    CRUCIBLE_TEST_ASSERT(test, is_whole);
}
void check_zero(TestRunnerCtx const& test, Block const& block) noexcept {
    bool is_zero = true;
    for (std::uint64_t offset = 0; offset < block.bytes; offset += 8 * kLineBytes)
        is_zero = is_zero && read_word(test, block.first + offset) == 0;
    each_offset(block, [&test, &block, &is_zero](std::uint64_t offset) noexcept {
        is_zero = is_zero && read_word(test, block.first + offset) == 0;
    });
    CRUCIBLE_TEST_ASSERT(test, is_zero);
}

// The blocks that a thread draws: their sizes, and the most of them at one time.
enum class Sizes : std::uint8_t {
    each,
    of_one_list,
    some_granules,
};
constexpr std::uint32_t kMostLive = 64;
// The blocks of each size that one of eight threads holds.  ThreadSanitizer has records of its own for each byte that a
// thread writes, so a thread holds fewer blocks there and takes more of them one after the other.
#if defined(__SANITIZE_THREAD__)
constexpr std::uint32_t kLiveOfEachSize = 4;
constexpr std::size_t kStepsOfEachSize = 100;
#else
constexpr std::uint32_t kLiveOfEachSize = 10;
constexpr std::size_t kStepsOfEachSize = 200;
#endif
struct Load final {
    Sizes sizes = Sizes::each;
    std::uint32_t live = 0;
    std::size_t steps = 0;
};

// The bytes of a block, a whole count of lines.  The counts of 36 to 39 granules share a list, and so do the ones of 64 to
// 71.
[[nodiscard]] std::uint64_t draw_bytes(PhiloxStream& draws, Sizes sizes) noexcept {
    std::uint64_t const word = draws.next_word();
    if (sizes == Sizes::of_one_list) return (word % 4 == 0 ? 33 + word / 4 % 3 : 64 + word / 4 % 8) * kGranule;
    if (sizes == Sizes::some_granules) return (33 + word % 7) * kGranule;
    auto const lines_below = [&draws](std::uint64_t bytes) noexcept {
        return draws.next_word() % (bytes / kLineBytes) * kLineBytes;
    };
    switch (word % 8) {
        case 0:
            return (33 + word / 8 % 3) * kGranule;
        case 1:
            return kLargestSlab + kLineBytes + lines_below(2 * kMiB);
        case 2:
        case 3:
            return (36 + word / 8 % 4) * kGranule;
        case 4:
            return (64 + word / 8 % 8) * kGranule;
        case 5:
            return 2 * kMiB + kLineBytes + lines_below(6 * kMiB);
        case 6:
            return word / 8 % 8 == 0 ? 24 * kMiB + lines_below(24 * kMiB) : 5 * kMiB;
        default:
            return kLineBytes + lines_below(word / 8 % 2 == 0 ? 120 * kKiB : kLargestSlab);
    }
}

// What a take can answer.  The child of a fork can find each turn of a node cut off.
enum class NoSpace : std::uint8_t {
    ends_the_test,
    is_possible,
};

[[nodiscard]] Block take_block(TestRunnerCtx const& test, PhiloxStream& draws, Sizes sizes, NoSpace no_space) noexcept {
    Block block{.first = 0, .bytes = draw_bytes(draws, sizes), .seed = draws.next_word()};
    core::ByteCount const bytes{block.bytes};
    // Only the threads with blocks of each size take them as threads of other nodes.
    std::uint32_t const way = draws.next_word() % 16 + (sizes == Sizes::each ? 0 : 8);
    bool const is_large = block.bytes > kLargestSlab;
    bool const is_zeroed = is_large && way < 3;
    if (is_zeroed) {
        block.first = static_cast<std::uint64_t>(alloc::process_large_blocks.take_zeroed(bytes));
    } else if (is_large && way < 8) {
        block.first = static_cast<std::uint64_t>(LargeTesting::take_large_on(test.cap(), way % 3, bytes));
    } else {
        block.first = static_cast<std::uint64_t>(RawHeap::take_of_address(test.cap(), bytes));
    }
    if (!block.is_there()) {
        CRUCIBLE_TEST_ASSERT(test, no_space == NoSpace::is_possible);
        return Block{};
    }
    if (is_zeroed) check_zero(test, block);
    write_pattern(test, block);
    return block;
}
void give_block(TestRunnerCtx const& test, Block const& block) noexcept {
    if (!block.is_there()) return;
    check_pattern(test, block);
    RawHeap::release_address(test.cap(), alloc::AddressWord{block.first});
}

// A place for a block between two threads.  A thread that finds it busy goes on with no exchange.
class MailBox final {
public:
    [[nodiscard]] Block exchange(Block const& own) noexcept {
        if (is_busy_.cas_acq_rel(0U, 1U).is_err()) return own;
        Block const taken{first_.load_acquire(), bytes_.load_acquire(), seed_.load_acquire()};
        first_.store_release(own.first);
        bytes_.store_release(own.bytes);
        seed_.store_release(own.seed);
        is_busy_.store_release(0U);
        return taken;
    }

private:
    core::Atomic<std::uint64_t> first_{0U};
    core::Atomic<std::uint64_t> bytes_{0U};
    core::Atomic<std::uint64_t> seed_{0U};
    core::Atomic<std::uint64_t> is_busy_{0U};
};
constexpr std::size_t kMailBoxes = 32;
using MailIndex = core::Index<kMailBoxes>;
constinit core::FixedArray<MailBox, kMailBoxes> mail_boxes{};
constinit core::Atomic<std::uint32_t> churners_left{0U};

[[nodiscard]] Block exchange_in(MailIndex box, Block const& own) noexcept {
    return mail_boxes.with_element(box, [&own](MailBox& one) noexcept { return one.exchange(own); });
}

// Many small blocks at one time, which need chunks with no page.
void take_small_blocks(TestRunnerCtx const& test, PhiloxStream& draws) noexcept {
    constexpr std::size_t kBurst = 200;
    core::FixedArray<Block, kBurst> blocks{};
    std::uint64_t const bytes = (1 + draws.next_word() % 12) * 4 * kKiB;
    for (core::Index<kBurst> const at : core::IndexRange<kBurst>{}) {
        Block block{.first = 0, .bytes = bytes, .seed = draws.next_word()};
        block.first = static_cast<std::uint64_t>(RawHeap::take_of_address(test.cap(), core::ByteCount{bytes}));
        CRUCIBLE_TEST_ASSERT(test, block.is_there());
        write_pattern(test, block);
        blocks.set(at, block);
    }
    for (Block const& block : blocks)
        give_block(test, block);
}

enum class Mail : std::uint8_t {
    with_the_others,
    none,
};

void churn(TestRunnerCtx const& test, PhiloxStream& draws, Load const& load, NoSpace no_space, Mail mail) noexcept {
    core::FixedArray<Block, kMostLive> live{};
    for (std::size_t step = 0; step < load.steps; ++step) {
        auto const slot = core::Index<kMostLive>::check(draws.next_word() % load.live).expect("a drawn slot");
        std::uint32_t const kind = draws.next_word() % 64;
        if (kind == 0 && load.sizes == Sizes::each) {
            take_small_blocks(test, draws);
        } else if (kind < 7 && mail == Mail::with_the_others) {
            if (live.at(slot).is_there()) check_pattern(test, live.at(slot));
            Block const taken = exchange_in(MailIndex::mask(draws.next_word()), live.at(slot));
            if (taken.is_there()) check_pattern(test, taken);
            live.set(slot, taken);
        } else if (!live.at(slot).is_there()) {
            live.set(slot, take_block(test, draws, load.sizes, no_space));
        } else {
            give_block(test, live.at(slot));
            live.set(slot, kind % 3 == 0 ? take_block(test, draws, load.sizes, no_space) : Block{});
        }
    }
    for (Block const& block : live)
        give_block(test, block);
}

// The one purger of the spaces of its process.
class RandomPurger final {
public:
    static void run_period(TestRunnerCtx const& test) noexcept {
        alloc::SpanPurgeWriter<RandomPurger> const writer{};
        std::size_t steps = 0;
        while (alloc::process_large_blocks.purge_old(writer).progress == alloc::PurgeProgress::carried)
            CRUCIBLE_TEST_ASSERT(test, ++steps < kMostPurgeSteps);
        alloc::process_large_blocks.flip(writer);
    }
};

struct ChildChurner final {
    std::uint64_t seed = 0;

    void operator()() const noexcept {
        PhiloxStream draws{seed};
        churn(context_of_test(), draws, Load{Sizes::each, 10, 80}, NoSpace::is_possible, Mail::none);
    }
};

void run_child(TestRunnerCtx const& test, Block const& before, std::uint64_t seed) noexcept {
    if (before.is_there()) check_pattern(test, before);
    PhiloxStream draws{seed};
    churn(test, draws, Load{Sizes::each, 10, 80}, NoSpace::is_possible, Mail::none);
    for (int period = 0; period < 3; ++period)
        RandomPurger::run_period(test);
    if constexpr (kChildStartsThreads) {
        ::fixy::thread::run_joined_raw_probe(context_of_threads(), test, "the threads of the child share its blocks",
                                             ::fixy::thread::ThreadOptions{}, ChildChurner{seed + 1},
                                             ChildChurner{seed + 2})
            .expect("the child starts its threads");
    }
    give_block(test, before);
    churn(test, draws, Load{Sizes::each, 10, 40}, NoSpace::is_possible, Mail::none);
    for (int period = 0; period < 3; ++period)
        RandomPurger::run_period(test);
}

template <class Body>
void run_process(TestRunnerCtx const& test, Body const& body) noexcept {
    constexpr fp::WaitLimit kChildLimit{120000};
    fp::ChildReport const report =
        fp::wait_within(fp::spawn_child(test, body).expect("the test starts a child"), kChildLimit)
            .expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(test, !report.is_ended_at_limit());
    ::crucible::test::require_clean_exit(test, report);
}

void fork_beside_the_others(TestRunnerCtx const& test, PhiloxStream& draws) noexcept {
    Block const before = take_block(test, draws, Sizes::each, NoSpace::ends_the_test);
    std::uint64_t const seed = std::uint64_t{draws.next_word()} << 32;
    run_process(test, [&test, &before, seed]() noexcept { run_child(test, before, seed); });
    give_block(test, before);
}

// A block of a count of granules from the heap door.
[[nodiscard]] Block take_granules(TestRunnerCtx const& test, PhiloxStream& draws, std::size_t granules) noexcept {
    Block block{.first = 0, .bytes = granules * kGranule, .seed = draws.next_word()};
    block.first = static_cast<std::uint64_t>(RawHeap::take_of_address(test.cap(), core::ByteCount{block.bytes}));
    CRUCIBLE_TEST_ASSERT(test, block.is_there());
    write_pattern(test, block);
    return block;
}

// The counts of 512 to 575 granules share a list.  Each count here is larger than the largest block that a thread keeps for
// its next take.
void take_behind_a_short_hole(TestRunnerCtx const& test, PhiloxStream& draws) noexcept {
    std::size_t const less = 512 + draws.next_word() % 8;
    std::size_t const more = 520 + draws.next_word() % 16;
    std::size_t const last = 33 + draws.next_word() % 7;
    std::size_t const count = less + 1 + draws.next_word() % (more - less);
    Block const short_one = take_granules(test, draws, less);
    Block const wall = take_granules(test, draws, 40);
    Block const long_one = take_granules(test, draws, more);
    Block const last_one = take_granules(test, draws, last);
    give_block(test, long_one);
    give_block(test, last_one);
    give_block(test, short_one);
    Block const first = take_granules(test, draws, count);
    Block const second = take_granules(test, draws, last);
    Block const third = take_granules(test, draws, 600 + draws.next_word() % 40);
    for (Block const& block : core::FixedArray<Block, 4>{first, second, third, wall})
        give_block(test, block);
}

struct ThreadAlone final {
    std::uint64_t seed = 0;
    Load load{};

    void operator()() const noexcept {
        TestRunnerCtx const test = context_of_test();
        PhiloxStream draws{seed};
        take_behind_a_short_hole(test, draws);
        churn(test, draws, load, NoSpace::ends_the_test, Mail::with_the_others);
    }
};

struct Churner final {
    std::uint64_t seed = 0;
    Load load{};
    std::size_t forks = 0;

    void operator()() const noexcept {
        TestRunnerCtx const test = context_of_test();
        PhiloxStream draws{seed};
        churn(test, draws, load, NoSpace::ends_the_test, Mail::with_the_others);
        for (std::size_t fork = 0; fork < forks; ++fork) {
            fork_beside_the_others(test, draws);
            churn(test, draws, load, NoSpace::ends_the_test, Mail::with_the_others);
        }
        static_cast<void>(churners_left.fetch_sub_acq_rel(1U));
    }
};

struct BusyPurger final {
    void operator()() const noexcept {
        while (churners_left.load_acquire() != 0)
            RandomPurger::run_period(context_of_test());
    }
};

// The addresses of the spaces of the process.
class Spaces final {
public:
    // The first block of the process stands in the mapping that begins with the first space.
    explicit Spaces(TestRunnerCtx const& test) noexcept {
        core::ByteCount const bytes{3 * kMiB};
        alloc::AddressWord const opened = alloc::process_large_blocks.take(bytes);
        constexpr std::uint64_t kSpaceBytes = std::uint64_t{alloc::kSpaceGranules} * kGranule;
        range_.first = ::crucible::test::record_of_mapping(test, static_cast<std::uint64_t>(opened))
                           .expect("a mapping holds the block")
                           .range.first;
        range_.end = range_.first + alloc::kSpaceCount * kSpaceBytes;
        CRUCIBLE_TEST_ASSERT(test, alloc::process_large_blocks.try_give(opened, bytes));
        CRUCIBLE_TEST_ASSERT(test, !alloc::process_large_blocks.holds(alloc::AddressWord{range_.first - 1})
                                       && alloc::process_large_blocks.holds(alloc::AddressWord{range_.first})
                                       && !alloc::process_large_blocks.holds(alloc::AddressWord{range_.end}));
    }

    [[nodiscard]] std::uint64_t count_resident_bytes(TestRunnerCtx const& test) const noexcept {
        return ::crucible::test::resident_bytes_in(test, range_);
    }

private:
    ::crucible::test::MappingRange range_{};
};

// The pages that the tables of the spaces can keep.  The shortest block has more than four times as many.
constexpr std::uint64_t kMostTableBytes = 512 * kKiB;

// Runs the threads to their end, and gives each block back that is left.  Then no page of a block stays.
template <class... Bodies>
void run_threads(TestRunnerCtx const& test, std::uint32_t churners, Bodies... bodies) noexcept {
    Spaces const spaces{test};
    churners_left.store_release(churners);
    ::fixy::thread::run_joined_raw_probe(context_of_threads(), test,
                                         "the threads share the blocks of the process on purpose",
                                         ::fixy::thread::ThreadOptions{}, static_cast<Bodies&&>(bodies)...)
        .expect("the host starts the threads of the program");
    // This thread keeps no block, so it gives the large ones back to their spaces itself.
    for (MailIndex const box : core::IndexRange<kMailBoxes>{}) {
        Block const left = exchange_in(box, Block{});
        if (!left.is_there()) continue;
        check_pattern(test, left);
        alloc::AddressWord const first{left.first};
        if (!alloc::process_large_blocks.try_give_address(first)) RawHeap::release_address(test.cap(), first);
    }
    for (int period = 0; period < 4; ++period)
        RandomPurger::run_period(test);
    alloc::LargeSpace::Census const facts = alloc::process_large_blocks.census();
    CRUCIBLE_TEST_ASSERT(test, facts.is_whole && facts.blocks + facts.returned + facts.framed_granules == 0);
    CRUCIBLE_TEST_ASSERT(test, spaces.count_resident_bytes(test) <= kMostTableBytes);
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    // The program has a purger of its own, and the spaces take one.
    ::fixy::pages::set_memory_helper(context_of_threads(), ::fixy::pages::MemoryHelper::off);
    ::fixy::check::property(test, plan, "one thread finds the bytes of its large blocks", ::fixy::check::RunCount{8},
                            [&test](::fixy::check::Draw& draw) noexcept {
                                Load const load{Sizes::of_one_list, 8, 400};
                                run_process(test, [&test, load, seed = draw.word()]() noexcept {
                                    run_threads(test, 0, ThreadAlone{seed, load});
                                });
                                return true;
                            });
    ::fixy::check::property(test, plan, "the purge ends beside two threads", ::fixy::check::RunCount{4},
                            [&test](::fixy::check::Draw& draw) noexcept {
                                Load const load{Sizes::some_granules, 48, 2000};
                                run_process(test, [&test, load, seed = draw.word()]() noexcept {
                                    run_threads(test, 2, Churner{seed, load, 0}, Churner{seed + 1, load, 0},
                                                BusyPurger{});
                                });
                                return true;
                            });
    ::fixy::check::property(test, plan, "each thread finds the bytes of its large blocks", ::fixy::check::RunCount{2},
                            [&test](::fixy::check::Draw& draw) noexcept {
                                Load const load{Sizes::each, kLiveOfEachSize, kStepsOfEachSize};
                                run_process(test, [&test, load, seed = draw.word()]() noexcept {
                                    run_threads(test, 8, Churner{seed, load, kForks}, Churner{seed + 1, load, kForks},
                                                Churner{seed + 2, load, 0}, Churner{seed + 3, load, 0},
                                                Churner{seed + 4, load, 0}, Churner{seed + 5, load, 0},
                                                Churner{seed + 6, load, 0}, Churner{seed + 7, load, 0}, BusyPurger{});
                                });
                                return true;
                            });
    ::fixy::check::pass(test, "test_alloc_large_random: PASSED\n");
    return 0;
}
