// The table of the storages of a call (storage_positions.h) against a plain
// search through each tensor of the call.
//
// The calls are random with a fixed seed.  Some tensors of a call share one
// storage, some have no key, as an asked tensor has none, and some have the
// null address, as an empty tensor has it.  For each storage of the program,
// also one that no tensor of the call has, the table and the search give the
// same count of matches, up to two, and the same last position.  One call has
// all its storages in one chain, so there only the equality of two keys tells
// them apart.

#include "../vessel/torch/storage_positions.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/Mix.h>

#include <cstdint>

namespace {

using ::crucible::vessel::replay::StorageMatch;
using ::crucible::vessel::replay::StoragePositions;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

constexpr uint32_t kMostTensors = 200;

// The storage of a tensor with no key.
constexpr uint32_t kNoStorage = UINT32_MAX;

// The storage of each tensor of one call.
using CallStorages = ::fixy::FixedList<uint32_t, kMostTensors>;

// The key of a storage: an address of its own for each storage, 64 bytes apart
// as an allocator gives them.  The storage 0 has the null address.  The
// addresses are the same in each run.
[[nodiscard]] ::fixy::AddressKey key_of_storage(uint32_t storage) noexcept {
    return ::fixy::AddressKey::of_null().lower_by(uint64_t{64} * storage);
}

[[nodiscard]] uint32_t count_tensors(CallStorages const& call) noexcept {
    return ::fixy::narrow<uint32_t>(call.size()).expect("the tensors of one call");
}

[[nodiscard]] StoragePositions table_of(CallStorages const& call) noexcept {
    return StoragePositions{::foundation::effects::testing::test().alloc, count_tensors(call),
                            [&call](uint32_t position) noexcept -> ::fixy::Option<::fixy::AddressKey> {
                                const uint32_t storage = *call.get(position).expect("a position of the call");
                                if (storage == kNoStorage) return ::fixy::none;
                                return ::fixy::some(key_of_storage(storage));
                            }};
}

// The answer of a search through each tensor of the call.
[[nodiscard]] ::fixy::Option<StorageMatch> search_storage(CallStorages const& call, uint32_t storage) noexcept {
    uint32_t matches = 0;
    uint32_t found = 0;
    uint32_t position = 0;
    for (uint32_t const held : call.view()) {
        if (held == storage) {
            ++matches;
            found = position;
        }
        ++position;
    }
    if (matches == 0) return ::fixy::none;
    return ::fixy::some(StorageMatch{.position = found, .is_only = matches == 1});
}

// How many finds of a run gave each kind of answer.
struct AnswerCounts {
    uint32_t absent = 0;
    uint32_t only = 0;
    uint32_t shared = 0;
};

// Compares the table of a call with the search for one storage.
void check_find(StoragePositions const& table, CallStorages const& call, uint32_t storage, AnswerCounts& counts) {
    const ::fixy::Option<StorageMatch> expected = search_storage(call, storage);
    const ::fixy::Option<StorageMatch> given = table.find(key_of_storage(storage));
    CRUCIBLE_TEST_ASSERT(kTest, given.is_some() == expected.is_some());
    if (expected.is_none()) ++counts.absent;
    for (StorageMatch const& match : expected) {
        ++(match.is_only ? counts.only : counts.shared);
        CRUCIBLE_TEST_ASSERT(kTest, given.is_some_and([&match](StorageMatch const& other) noexcept {
            return other.position == match.position && other.is_only == match.is_only;
        }));
    }
}

// Random calls of 0 to kMostTensors tensors over few or many storages.
void test_random_calls_match_a_search() {
    uint64_t state = 0x5eed;
    const auto draw = [&state](uint32_t below) noexcept {
        state = ::foundation::reflect::fmix64(state + 0x9E3779B97F4A7C15ULL);
        return ::fixy::narrow<uint32_t>(state % below).expect("a draw below the bound");
    };
    AnswerCounts counts{};
    for (uint32_t round = 0; round < 400; ++round) {
        const uint32_t tensors = draw(kMostTensors + 1);
        const uint32_t storages = 1 + draw(2 * kMostTensors);
        CallStorages call{};
        for (uint32_t position = 0; position < tensors; ++position)
            (void)call.append(draw(16) == 0 ? kNoStorage : draw(storages)).expect("the list holds the call");
        const StoragePositions table = table_of(call);
        for (uint32_t storage = 0; storage <= storages; ++storage)
            check_find(table, call, storage, counts);
    }
    CRUCIBLE_TEST_ASSERT(kTest, counts.absent > 1000 && counts.only > 1000 && counts.shared > 1000);
}

// A full call whose storages all have a hash with the same low bits, so each
// tensor stands in one chain.  50 storages have two tensors, 100 have one, and
// 50 more of the same chain have none.
void test_one_chain_is_judged_by_the_key() {
    // The table of a full call has 256 homes.
    constexpr uint64_t kHomeMask = 255;
    CallStorages crowd{};
    for (uint32_t storage = 0; crowd.size() < kMostTensors; ++storage) {
        if ((key_of_storage(storage).hash() & kHomeMask) == 0)
            (void)crowd.append(storage).expect("the list holds the crowd");
    }
    constexpr uint32_t kHeldStorages = 150;
    CallStorages call{};
    for (uint32_t position = 0; position < kMostTensors; ++position)
        (void)call.append(*crowd.get(position % kHeldStorages).expect("a storage of the crowd"))
            .expect("the list holds the call");
    const StoragePositions table = table_of(call);
    AnswerCounts counts{};
    for (uint32_t const storage : crowd.view())
        check_find(table, call, storage, counts);
    CRUCIBLE_TEST_ASSERT(kTest, counts.shared == 50 && counts.only == 100 && counts.absent == 50);
}

// Two arguments that share one storage, with a tensor of its own between them.
void test_shared_storage_is_no_only_match() {
    constexpr ::fixy::FixedArray<uint32_t, 3> kStorages{7, 9, 7};
    CallStorages call{};
    for (uint32_t const storage : kStorages)
        (void)call.append(storage).expect("the list holds the call");
    const StoragePositions table = table_of(call);
    AnswerCounts counts{};
    for (uint32_t storage = 0; storage < 10; ++storage)
        check_find(table, call, storage, counts);
    CRUCIBLE_TEST_ASSERT(kTest, counts.shared == 1 && counts.only == 1 && counts.absent == 8);
}

// A call with no tensor, and a call whose tensors have no key.  No find gives
// a position.
void test_call_with_no_key_gives_no_match() {
    CallStorages unkeyed{};
    for (uint32_t position = 0; position < 3; ++position)
        (void)unkeyed.append(kNoStorage).expect("the list holds the call");
    AnswerCounts counts{};
    for (uint32_t storage = 0; storage < 10; ++storage) {
        check_find(table_of(CallStorages{}), CallStorages{}, storage, counts);
        check_find(table_of(unkeyed), unkeyed, storage, counts);
    }
    CRUCIBLE_TEST_ASSERT(kTest, counts.absent == 20);
}

}  // namespace

int main() {
    test_random_calls_match_a_search();
    test_one_chain_is_judged_by_the_key();
    test_shared_storage_is_no_only_match();
    test_call_with_no_key_gives_no_match();
    ::fixy::check::pass(kTest, "test_vessel_storage_positions: PASS\n");
    return 0;
}
