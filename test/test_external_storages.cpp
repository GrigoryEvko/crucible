// Tests of the storages that the external slots of a replay hold
// (crucible/ExternalStorages.h).
//
//   bind       the first read of a slot takes its storage, and the next iteration
//              finds it there
//   one to two a later read of a slot with another storage is another program
//   two to one two slots that the region only reads can hold one storage.  When it
//              writes one of them, this is another program, for a write before the
//              other read and for a write after it
//   swap       two slots that trade their storages from one iteration to the next
//              are one program, and so is a slot that takes the storage that a slot
//              held in the iteration before, also when the region writes them
//   sharers    a storage in more slots than the bound is another program for a region
//              with a write, and not for one with none
//   period     an equal address with an unknown generation of another period is the
//              same storage, and one with a known generation is another one
//   forget     a slot with no storage takes the next one in each place of the list
//   model      random iterations agree with a model that compares each pair of reads

#include <crucible/ExternalStorages.h>

#include <crucible/TensorMeta.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "foundation/philox_stream.h"

#include <cstddef>
#include <cstdint>

namespace {

using crucible::AllocationCount;
using crucible::AllocatorEpoch;
using crucible::ExternalStorages;
using crucible::SlotId;
using crucible::StorageGeneration;
using crucible::StorageKey;
using crucible::test::PhiloxStream;
using Taken = ExternalStorages::Taken;
using ::fixy::check::pass;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The key of a synthetic storage.  Nothing reads the address.
[[nodiscard]] StorageKey key_of(std::uint64_t number, StorageGeneration generation = StorageGeneration{}) noexcept {
    crucible::TensorMeta meta{};
    meta.data_ptr = crucible::mint_synthetic_data_ptr(crucible::SyntheticAddress{0x10000 + number * 64});
    meta.storage_generation = generation;
    return crucible::storage_key(meta);
}

using Slots = ::fixy::View<std::uint32_t const>;

// The storages of a region, and the list of its reads.
class Replay final {
public:
    // Starts a region with the count of slots.  Its reads, in their order, are the slots
    // of reads, and its ops can write the slots of written.
    void start(std::uint32_t slots, Slots reads, Slots written) noexcept {
        auto const alloc = ::foundation::effects::testing::test().alloc;
        storages_.start(alloc, slots);
        is_first_ = decltype(is_first_){};
        for (std::uint32_t const slot : reads)
            (void)is_first_.append(storages_.note_read(SlotId{slot})).expect("the list of a test has few reads");
        if (written.size() == 0) return;
        storages_.start_writes(alloc, slots);
        for (std::uint32_t const slot : written)
            storages_.note_write(SlotId{slot});
        std::uint32_t position = 0;
        for (std::uint32_t const slot : reads) {
            if (is_first_at_(position)) storages_.note_first_read(SlotId{slot}, position);
            ++position;
        }
    }

    // One read of the live iteration: true when it agrees with the region.
    [[nodiscard]] bool read(std::uint32_t slot, StorageKey const& live, std::uint32_t position) noexcept {
        return holds(slot, live)
            || storages_.take(SlotId{slot}, live, {.position = position, .is_first = is_first_at_(position)})
                   == Taken::takes;
    }

    [[nodiscard]] bool holds(std::uint32_t slot, StorageKey const& live) const noexcept {
        return storages_.holds(SlotId{slot}, live);
    }

    void forget(std::uint32_t slot) noexcept { storages_.forget(SlotId{slot}); }
    void clear() noexcept { storages_.clear(); }

private:
    [[nodiscard]] bool is_first_at_(std::uint32_t position) const noexcept {
        return *is_first_.view().get(position).expect("a read of the list");
    }

    ExternalStorages storages_{};
    ::fixy::FixedList<bool, 64> is_first_{};
};

// The slots that the ops of a region can write: count of them from the slot first on.
struct Written final {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};
constexpr Written kNoSlot{};
constexpr Written kFirstSlot{.first = 0, .count = 1};
constexpr Written kSecondSlot{.first = 1, .count = 1};
constexpr Written kThirdSlot{.first = 2, .count = 1};
constexpr Written kBothSlots{.first = 0, .count = 2};

// Starts a region whose ops can write some slots.
void start_region(Replay& replay, std::uint32_t slots, Slots reads, Written written) noexcept {
    ::fixy::FixedList<std::uint32_t, 2> list{};
    for (std::uint32_t slot = 0; slot < written.count; ++slot)
        (void)list.append(written.first + slot).expect("a region of a test writes at most two slots");
    replay.start(slots, reads, list.view());
}

constexpr ::fixy::FixedArray<std::uint32_t, 2> kReadsOfTwoSlots{0, 1};
constexpr ::fixy::FixedArray<std::uint32_t, 2> kReadsOfOneSlot{0, 0};

void test_bind() {
    constexpr ::fixy::FixedArray<std::uint32_t, 3> kReads{0, 1, 0};
    for (Written const written : ::fixy::FixedArray<Written, 2>{kNoSlot, kFirstSlot}) {
        Replay replay{};
        start_region(replay, 2, kReads.view(), written);
        CRUCIBLE_TEST_ASSERT(kTest, !replay.holds(0, key_of(1)));
        for (int iteration = 0; iteration < 3; ++iteration) {
            CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(1), 0) && replay.read(1, key_of(2), 1));
            CRUCIBLE_TEST_ASSERT(kTest, replay.holds(0, key_of(1)) && replay.holds(1, key_of(2)));
        }
    }
    pass(kTest, "  a slot holds the storage of its first read in the next iteration\n");
}

void test_one_to_two() {
    for (Written const written : ::fixy::FixedArray<Written, 2>{kNoSlot, kFirstSlot}) {
        Replay replay{};
        start_region(replay, 1, kReadsOfOneSlot.view(), written);
        CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(1), 0) && replay.read(0, key_of(1), 1));
        CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(1), 0) && !replay.read(0, key_of(2), 1));
        CRUCIBLE_TEST_ASSERT(kTest, replay.holds(0, key_of(1)));
        // The first read can bring another storage, when the later one reads it too.
        CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(3), 0) && replay.read(0, key_of(3), 1));
    }
    pass(kTest, "  a later read of a slot with another storage is another program\n");
}

void test_two_to_one() {
    // The region writes neither of the two slots: one storage in both, and then two again.
    for (Written const written : ::fixy::FixedArray<Written, 2>{kNoSlot, kThirdSlot}) {
        Replay replay{};
        start_region(replay, 3, kReadsOfTwoSlots.view(), written);
        for (std::uint64_t const second : ::fixy::FixedArray<std::uint64_t, 4>{2, 1, 1, 2})
            CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(1), 0) && replay.read(1, key_of(second), 1));
    }

    // The region writes the slot of its first read or of its second one.  The shared storage
    // is the one that the first slot or the second slot held before, or a new one.
    for (Written const written : ::fixy::FixedArray<Written, 2>{kFirstSlot, kSecondSlot}) {
        for (std::uint64_t const shared : ::fixy::FixedArray<std::uint64_t, 3>{1, 2, 3}) {
            Replay replay{};
            start_region(replay, 2, kReadsOfTwoSlots.view(), written);
            CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(1), 0) && replay.read(1, key_of(2), 1));
            CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(shared), 0));
            CRUCIBLE_TEST_ASSERT(kTest, !replay.holds(1, key_of(shared)) && !replay.read(1, key_of(shared), 1));
        }
    }
    pass(kTest, "  two slots with one storage are another program only when the region writes one\n");
}

void test_swap() {
    for (Written const written : ::fixy::FixedArray<Written, 3>{kNoSlot, kFirstSlot, kBothSlots}) {
        Replay replay{};
        start_region(replay, 2, kReadsOfTwoSlots.view(), written);
        for (std::uint64_t iteration = 0; iteration < 64; ++iteration) {
            std::uint64_t const turn = iteration % 2;
            CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(turn), 0) && replay.read(1, key_of(1 - turn), 1));
        }
        // The second slot takes the storage of the first one, which takes a new one before.
        for (std::uint64_t iteration = 0; iteration < 64; ++iteration)
            CRUCIBLE_TEST_ASSERT(kTest,
                                 replay.read(0, key_of(iteration + 1), 0) && replay.read(1, key_of(iteration), 1));
    }
    pass(kTest, "  slots that trade their storages between two iterations are one program\n");
}

void test_sharers() {
    constexpr std::uint32_t kReaders = ExternalStorages::kMostSharers + 1;
    ::fixy::FixedArray<std::uint32_t, kReaders> reads{};
    for (::fixy::Index<kReaders> const read : ::fixy::IndexRange<kReaders>{})
        reads.set(read, ::fixy::narrow<std::uint32_t>(read.raw()).expect("a read of the region fits 32 bits"));
    // The slot past the readers is the one that the region writes.
    for (Written const written : ::fixy::FixedArray<Written, 2>{kNoSlot, Written{.first = kReaders, .count = 1}}) {
        Replay replay{};
        start_region(replay, kReaders + 1, reads.view(), written);
        for (std::uint32_t slot = 0; slot + 1 < kReaders; ++slot)
            CRUCIBLE_TEST_ASSERT(kTest, replay.read(slot, key_of(1), slot));
        CRUCIBLE_TEST_ASSERT(kTest, replay.read(kReaders - 1, key_of(1), kReaders - 1) == (written.count == 0));
        CRUCIBLE_TEST_ASSERT(kTest, replay.read(kReaders - 1, key_of(2), kReaders - 1));
    }
    pass(kTest, "  a region with a write bounds the slots of one storage\n");
}

void test_period() {
    auto const unknown = [](std::uint32_t epoch) noexcept { return StorageGeneration::unknown(AllocatorEpoch{epoch}); };
    auto const known = [](std::uint32_t count) noexcept { return StorageGeneration::known(AllocationCount{count}); };
    for (Written const written : ::fixy::FixedArray<Written, 2>{kNoSlot, kFirstSlot}) {
        Replay replay{};
        start_region(replay, 1, kReadsOfOneSlot.view(), written);
        CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(1, unknown(1)), 0));
        CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(1, unknown(2)), 1));
        CRUCIBLE_TEST_ASSERT(kTest, !replay.read(0, key_of(2, unknown(2)), 1));
        CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(1, known(7)), 0));
        CRUCIBLE_TEST_ASSERT(kTest, !replay.read(0, key_of(1, known(8)), 1));
    }
    // The build gives two slots to a storage that lives across two periods.  A program whose
    // allocator starts a period in the middle of each iteration keeps its region.
    Replay replay{};
    start_region(replay, 2, kReadsOfTwoSlots.view(), kSecondSlot);
    for (std::uint32_t iteration = 0; iteration < 8; ++iteration) {
        CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(1, unknown(iteration)), 0));
        CRUCIBLE_TEST_ASSERT(kTest, replay.read(1, key_of(1, unknown(iteration + 1)), 1));
    }
    pass(kTest, "  a new period of the allocator makes no other storage, and a new generation does\n");
}

void test_forget() {
    constexpr ::fixy::FixedArray<std::uint32_t, 3> kReads{0, 0, 1};
    for (Written const written : ::fixy::FixedArray<Written, 2>{kNoSlot, kFirstSlot}) {
        Replay replay{};
        start_region(replay, 2, kReads.view(), written);
        CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(1), 0));
        replay.forget(0);
        replay.forget(0);
        CRUCIBLE_TEST_ASSERT(kTest, !replay.holds(0, key_of(1)) && !replay.holds(0, StorageKey{}));
        // The slot keeps the fact that the region writes it.
        CRUCIBLE_TEST_ASSERT(kTest, replay.read(0, key_of(2), 1));
        CRUCIBLE_TEST_ASSERT(kTest, replay.read(1, key_of(2), 2) == (written.count == 0));
        replay.clear();
        replay.forget(0);
        CRUCIBLE_TEST_ASSERT(kTest, !replay.holds(0, key_of(2)));
    }
    pass(kTest, "  a slot with no storage takes the next one\n");
}

// The model keeps the storage of each read of one iteration, and it compares each pair of
// reads: one slot has one storage, and two slots have one only with no write to them.
constexpr std::size_t kModelSlots = 24;
constexpr std::size_t kModelReads = 48;

struct ModelRegion {
    ::fixy::FixedArray<std::uint32_t, kModelReads> slot_of_read{};
    ::fixy::FixedList<std::uint32_t, kModelSlots> written{};

    [[nodiscard]] bool writes(std::uint32_t slot) const noexcept {
        return written.view().walk().any_of([slot](std::uint32_t other) noexcept { return other == slot; });
    }

    void start(Replay& replay) const noexcept { replay.start(kModelSlots, slot_of_read.view(), written.view()); }
};

// A region whose first reads name each slot, and whose later reads name random ones.  A
// slot is written with the chance of writes in 39.
[[nodiscard]] ModelRegion make_model_region(PhiloxStream& random, std::uint64_t writes) noexcept {
    ModelRegion region{};
    for (::fixy::Index<kModelReads> const read : ::fixy::IndexRange<kModelReads>{}) {
        std::uint64_t const slot = read.raw() < kModelSlots ? read.raw() : random.below(kModelSlots);
        region.slot_of_read.set(read, ::fixy::narrow<std::uint32_t>(slot).expect("a slot of the model fits 32 bits"));
    }
    for (std::uint32_t slot = 0; slot < kModelSlots; ++slot) {
        if (random.below(39) < writes) (void)region.written.append(slot).expect("the list has room for each slot");
    }
    return region;
}

// Runs one iteration that draws the storage of each slot from a set of storages.  Each read
// must get the answer of the model.  True when each read agreed with the region.
[[nodiscard]] bool run_model_iteration(Replay& replay, ModelRegion const& region, PhiloxStream& random,
                                       std::uint64_t set_of_storages) noexcept {
    ::fixy::FixedArray<std::uint64_t, kModelSlots> storage_of_slot{};
    for (::fixy::Index<kModelSlots> const slot : ::fixy::IndexRange<kModelSlots>{})
        storage_of_slot.set(slot, random.below(set_of_storages));
    bool const breaks_a_read = random.below(8) == 0;
    std::uint64_t const broken = random.below(kModelReads);
    ::fixy::FixedArray<std::uint64_t, kModelReads> live{};
    for (::fixy::Index<kModelReads> const read : ::fixy::IndexRange<kModelReads>{}) {
        std::uint32_t const slot = region.slot_of_read.at(read);
        std::uint64_t storage =
            storage_of_slot.at(::fixy::Index<kModelSlots>::check(slot).expect("a slot of the model"));
        if (breaks_a_read && read.raw() == broken) storage = random.below(set_of_storages);
        live.set(read, storage);
        bool is_expected = true;
        for (::fixy::Index<kModelReads> const earlier : ::fixy::IndexRange<kModelReads>{}) {
            if (earlier.raw() >= read.raw()) break;
            std::uint32_t const other = region.slot_of_read.at(earlier);
            bool const is_one_storage = live.at(earlier) == storage;
            bool const can_share = other == slot || (!region.writes(slot) && !region.writes(other));
            if (is_one_storage ? !can_share : other == slot) is_expected = false;
        }
        bool const agrees =
            replay.read(slot, key_of(storage),
                        ::fixy::narrow<std::uint32_t>(read.raw()).expect("a read of the region fits 32 bits"));
        CRUCIBLE_TEST_ASSERT(kTest, agrees == is_expected);
        if (!agrees) return false;
    }
    return true;
}

void test_model() {
    PhiloxStream random{2027};
    std::uint32_t agreed = 0;
    std::uint32_t refused = 0;
    Replay replay{};
    // The regions go from no write to a write in each slot.
    for (std::uint64_t writes = 0; writes < 40; ++writes) {
        ModelRegion const region = make_model_region(random, writes);
        region.start(replay);
        for (std::uint64_t iteration = 0; iteration < 200; ++iteration) {
            // A small set moves the storages between the slots, and a large one keeps them apart.
            if (run_model_iteration(replay, region, random, iteration % 2 == 0 ? 4000 : 400)) {
                ++agreed;
            } else {
                ++refused;
                // A divergence starts the rows of the region again.
                region.start(replay);
            }
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, agreed > 2000 && refused > 1000);
    pass(kTest, "  random iterations agree with the model of each pair of reads\n");
}

}  // namespace

int main() {
    test_bind();
    test_one_to_two();
    test_two_to_one();
    test_swap();
    test_sharers();
    test_period();
    test_forget();
    test_model();
    return 0;
}
