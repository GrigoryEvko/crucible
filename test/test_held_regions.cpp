// The table of the leases of the regions that a foreground holds, and its
// cells (crucible/HeldRegions.h).
//
// Each insert and each remove of a lease writes the cells, so the cells hold
// the store word of each lease of a region of the pipeline after each change.
// A holder takes its new lease before it ends its old one.  A read takes the
// words of one finished write.  The last case runs a writer and a reader on
// two threads, and the thread sanitizer reports no race on the cells.

#include <crucible/HeldRegionWords.h>
#include <crucible/HeldRegions.h>
#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

using crucible::ConstRegionLink;
using crucible::DagRef;
using crucible::HeldRegions;
using crucible::RegionNode;
using Holder = HeldRegions::Holder;
using RegionWord = crucible::BackgroundThread::RegionWord;

// An arena of nodes of regions, which outlives each lease of one of them.
class Regions final {
public:
    [[nodiscard]] DagRef<RegionNode const> make() noexcept {
        return ::foundation::core::with_arena_frame(arena_, [](auto& frame) noexcept {
            return crucible::mint_dag_node<crucible::RegionNode>(kAlloc, frame).weaken();
        });
    }

private:
    ::fixy::BumpArena<crucible::DagArena> arena_ = ::fixy::mint_bump_arena<crucible::DagArena>(
        ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 14});
};

// The store word of the slot index with the first live generation.
[[nodiscard]] RegionWord word_at(uint32_t index) noexcept { return RegionWord{(uint64_t{1} << 32) | index}; }

// The origin of the region of the store at the word of word_at.
[[nodiscard]] HeldRegions::Origin origin_at(uint32_t index) noexcept { return HeldRegions::Origin{word_at(index)}; }

// The generation and the count of the words of the last write.
struct Written {
    uint64_t generation = 0;
    uint64_t count = 0;
};

[[nodiscard]] Written read_written(HeldRegions const& held) noexcept {
    return HeldRegions::CellReader::try_read(held)
        .map([](HeldRegions::Read read) noexcept {
            return Written{.generation = read.generation, .count = read.words.size()};
        })
        .expect("no write stands open on the thread of the writer");
}

// True when the lease of holder holds region.  The table reads the region in
// the body that lends it.
[[nodiscard]] bool leases_region(HeldRegions const& held, HeldRegions::Holder const& holder,
                                 crucible::DagRef<crucible::RegionNode const> region) noexcept {
    return held
        .with_region(holder,
                     [region](crucible::RegionNode const& leased) noexcept {
                         return ::fixy::same_target(::fixy::some(::fixy::to(leased)), ::fixy::some(region));
                     })
        .value_or(false);
}

// True when the holder holds no lease of a region.
[[nodiscard]] bool leases_no_region(HeldRegions const& held, HeldRegions::Holder const& holder) noexcept {
    return held.with_region(holder, [](crucible::RegionNode const&) noexcept {}).is_none();
}

// True when the last write holds the word.
[[nodiscard]] bool names_word(HeldRegions const& held, RegionWord word) noexcept {
    const HeldRegions::Read read =
        HeldRegions::CellReader::try_read(held).expect("no write stands open on the thread of the writer");
    bool is_named = false;
    for (const RegionWord held_word : read.words) {
        is_named = is_named || held_word == word;
    }
    return is_named;
}

// A lease writes the store word of its region into the cells, and the end of
// the lease takes it out.  A lease of a load writes no word.  Each change is
// one write.
void test_a_lease_writes_its_word() {
    Regions regions{};
    HeldRegions held{kAlloc};
    const DagRef<RegionNode const> first = regions.make();
    const DagRef<RegionNode const> loaded = regions.make();

    CRUCIBLE_TEST_ASSERT(kTest, read_written(held).generation == 0 && read_written(held).count == 0);

    Holder taken{};
    held.hold_new(taken, origin_at(3), first);
    CRUCIBLE_TEST_ASSERT(kTest, taken.is_held() && held.lease_count() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, read_written(held).generation == 1 && read_written(held).count == 1);
    CRUCIBLE_TEST_ASSERT(kTest, names_word(held, word_at(3)) && !names_word(held, word_at(4)));
    CRUCIBLE_TEST_ASSERT(kTest, leases_region(held, taken, first));

    Holder load{};
    held.hold_new(load, HeldRegions::LoadSlot::check(2).expect("a slot of a load"), loaded);
    CRUCIBLE_TEST_ASSERT(kTest, held.lease_count() == 2 && read_written(held).count == 1);
    CRUCIBLE_TEST_ASSERT(kTest, held.names_load(HeldRegions::LoadSlot::check(2).expect("a slot of a load")));
    CRUCIBLE_TEST_ASSERT(kTest, !held.names_load(HeldRegions::LoadSlot::check(1).expect("a slot of a load")));

    held.drop(taken);
    CRUCIBLE_TEST_ASSERT(kTest, !taken.is_held() && leases_no_region(held, taken));
    CRUCIBLE_TEST_ASSERT(kTest, read_written(held).generation == 3 && read_written(held).count == 0);
    CRUCIBLE_TEST_ASSERT(kTest, !names_word(held, word_at(3)));

    // A holder with no lease ends nothing, and writes nothing.
    held.drop(taken);
    CRUCIBLE_TEST_ASSERT(kTest, read_written(held).generation == 3);
    held.drop(load);
    CRUCIBLE_TEST_ASSERT(kTest, held.lease_count() == 0);
    ::fixy::check::pass(kTest, "  a_lease_writes_its_word: PASSED\n");
}

// A second lease of a region outlives the end of the first one, and a holder
// that changes its region takes the new lease before it ends the old one: the
// write between the two names both words.
void test_a_holder_takes_the_new_lease_first() {
    Regions regions{};
    HeldRegions held{kAlloc};
    const DagRef<RegionNode const> first = regions.make();
    const DagRef<RegionNode const> second = regions.make();

    Holder taken{};
    Holder walk{};
    held.hold_new(taken, origin_at(1), first);
    held.hold(walk, taken);
    CRUCIBLE_TEST_ASSERT(kTest, held.lease_count() == 2 && read_written(held).count == 2);
    held.drop(taken);
    CRUCIBLE_TEST_ASSERT(kTest, leases_region(held, walk, first));
    CRUCIBLE_TEST_ASSERT(kTest, names_word(held, word_at(1)));

    const uint64_t before = read_written(held).generation;
    held.hold_new(walk, origin_at(2), second);
    // The take and the end are two writes, in that order.
    CRUCIBLE_TEST_ASSERT(kTest, read_written(held).generation == before + 2);
    CRUCIBLE_TEST_ASSERT(kTest, names_word(held, word_at(2)) && !names_word(held, word_at(1)));
    CRUCIBLE_TEST_ASSERT(kTest, held.lease_count() == 1);

    // A hold from a holder with no lease ends the lease of the target.
    held.hold(walk, taken);
    CRUCIBLE_TEST_ASSERT(kTest, !walk.is_held() && held.lease_count() == 0);
    ::fixy::check::pass(kTest, "  a_holder_takes_the_new_lease_first: PASSED\n");
}

// Each holder holds at most one lease, and the table has one slot more than
// the holders, so the holders of a Vigil never fill it.  A lease past the
// last slot is a defect of the holders, and the process ends.
void test_a_full_table_ends_the_process() {
    Regions regions{};
    HeldRegions held{kAlloc};
    const DagRef<RegionNode const> region = regions.make();
    Holder h0{}, h1{}, h2{}, h3{}, h4{}, h5{}, h6{}, h7{}, h8{}, h9{}, h10{}, h11{};
    held.hold_new(h0, origin_at(0), region);
    held.hold_new(h1, origin_at(0), region);
    held.hold_new(h2, origin_at(0), region);
    held.hold_new(h3, origin_at(0), region);
    held.hold_new(h4, origin_at(0), region);
    held.hold_new(h5, origin_at(0), region);
    held.hold_new(h6, origin_at(0), region);
    held.hold_new(h7, origin_at(0), region);
    held.hold_new(h8, origin_at(0), region);
    held.hold_new(h9, origin_at(0), region);
    held.hold_new(h10, origin_at(0), region);
    held.hold_new(h11, origin_at(0), region);
    CRUCIBLE_TEST_ASSERT(kTest, held.lease_count() == HeldRegions::CAP);
    ::fixy::check::expect_dies(
        kTest,
        [&held, region] noexcept {
            Holder extra{};
            held.hold_new(extra, origin_at(0), region);
        },
        ::fixy::TextView{"the table of leases is full"});
    ::fixy::check::pass(kTest, "  a_full_table_ends_the_process: PASSED\n");
}

// A holder of a different table can bind to the doors of a table, and no type
// refuses it.  The end of its lease names no lease of this table, so the
// process ends at the fatal invariant of the end of a lease, which names the
// route.
void test_a_holder_of_a_different_table_ends_the_process() {
    Regions regions{};
    HeldRegions held{kAlloc};
    HeldRegions other{kAlloc};
    const DagRef<RegionNode const> region = regions.make();
    Holder foreign{};
    other.hold_new(foreign, origin_at(1), region);
    ::fixy::check::expect_dies(
        kTest, [&held, &foreign] noexcept { held.drop(foreign); }, ::fixy::TextView{"a holder of a different table"});
    CRUCIBLE_TEST_ASSERT(kTest, other.lease_count() == 1 && held.lease_count() == 0);
    ::fixy::check::pass(kTest, "  a_holder_of_a_different_table_ends_the_process: PASSED\n");
}

// Two threads: the writer takes and ends one lease in turn, so each write of
// an odd generation names the word and each write of an even generation names
// none.  A read that mixes two writes shows a count that its generation does
// not give.  The reader ends when it reads the last write.
void test_a_read_mixes_no_two_writes() {
    constexpr uint64_t WRITES = 200000;
    Regions regions{};
    HeldRegions held{kAlloc};
    const DagRef<RegionNode const> region = regions.make();

    auto write_each = [&held, region] noexcept {
        Holder holder{};
        for (uint64_t generation = 1; generation <= WRITES; ++generation) {
            if (generation % 2 == 1) {
                held.hold_new(holder, origin_at(5), region);
            } else {
                held.drop(holder);
            }
        }
        return uint64_t{0};
    };
    auto read_each = [&held] noexcept {
        uint64_t mixed = 0;
        uint64_t last = 0;
        while (last != WRITES) {
            for (const HeldRegions::Read& read : HeldRegions::CellReader::try_read(held)) {
                const uint64_t expected = read.generation % 2;
                const bool is_first_word_of_five =
                    read.words.get(0).is_some_and([](auto const& first) noexcept { return *first == word_at(5); });
                mixed += read.words.size() == expected ? 0u : 1u;
                mixed += read.words.size() == 1 && !is_first_word_of_five ? 1u : 0u;
                mixed += read.generation < last ? 1u : 0u;
                last = read.generation;
            }
            CRUCIBLE_SPIN_PAUSE;
        }
        return mixed;
    };
    auto const counts = ::fixy::thread::run_joined_raw_probe(
                            ::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, kTest,
                            "one writer and one reader of the cells of a foreground", ::fixy::thread::ThreadOptions{},
                            std::move(write_each), std::move(read_each))
                            .expect("the probe starts two threads");
    CRUCIBLE_TEST_ASSERT(kTest, counts.at(::fixy::index<1>()) == 0 && "a read took the cells of two writes");
    CRUCIBLE_TEST_ASSERT(kTest, read_written(held).generation == WRITES);
    ::fixy::check::pass(kTest, "  a_read_mixes_no_two_writes: PASSED\n");
}

}  // namespace

int main() {
    test_a_lease_writes_its_word();
    test_a_holder_takes_the_new_lease_first();
    test_a_full_table_ends_the_process();
    test_a_holder_of_a_different_table_ends_the_process();
    test_a_read_mixes_no_two_writes();
    ::fixy::check::pass(kTest, "test_held_regions: all tests PASSED\n");
    return 0;
}
