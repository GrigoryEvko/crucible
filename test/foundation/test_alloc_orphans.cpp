// The orphan stacks of foundation/alloc/Orphans.h over a small table of fake
// records, on two nodes.
//
//   - Each node has its own stack, last in first out.
//   - The order of a claim on a table of four records: an orphan of the node
//     first, then a fresh record, and an orphan of another node only when the
//     table holds no fresh record.  A full table with no orphan gives none.
//   - Eight threads claim and give back records of a table of six records on
//     two nodes.  No record has two holders at one time, and after the run
//     the stacks hold each built record once.

#include <foundation/alloc/Orphans.h>
#include <foundation/alloc/RecordTable.h>
#include <foundation/alloc/Records.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/NumaNode.h>
#include <foundation/os/PageSource.h>

#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

struct FakeTag final {};

// A record with the link of its stack and the index of the thread that holds
// it, or zero.
struct FakeRecord {
    core::Atomic<alloc::RecordLink<FakeRecord, FakeTag>> link{};
    core::Atomic<std::uint32_t> holder{0};
};

using FakeTable = alloc::RecordTable<FakeRecord, FakeTag>;
using FakeBuilt = alloc::Built<FakeRecord, FakeTag>;
using FakeStacks = alloc::NodeStacks<FakeRecord, FakeTag, &FakeRecord::link>;

// The fresh records of a table: the next index, up to the count of the table.
struct FakeFresh {
    FakeTable const& table;
    core::Atomic<std::uint32_t> next{0};

    [[nodiscard]] core::Option<FakeBuilt> take() noexcept {
        std::uint32_t const index = next.fetch_add_acq_rel(1);
        if (index >= table.count().raw()) return core::none;
        return table.build(alloc::RecordIndex{index})
            .match([](FakeBuilt built) noexcept { return core::Option<FakeBuilt>::some(built); },
                   [](os::Errno) noexcept -> core::Option<FakeBuilt> {
                       core::fatal("the host commits a page of fake records");
                   });
    }
};

constexpr os::NumaNodeId kNodeZero = os::NumaNodeId::constant<0>();
constexpr os::NumaNodeId kNodeOne = os::NumaNodeId::constant<1>();

// A reservation of one page for the fake records.
[[nodiscard]] os::Reservation reserve_page() noexcept {
    return os::reserve(core::ByteCount{std::size_t{4096}}, os::ReserveAlignment::page)
        .expect("the host reserves a page");
}

[[nodiscard]] alloc::RecordPlace place_of(std::size_t count) noexcept {
    return alloc::RecordPlace{.offset = core::ByteCount{std::size_t{0}},
                              .count = core::ElementCount{count},
                              .step = core::ByteCount{std::size_t{4096}}};
}

[[nodiscard]] bool is_record(core::Option<FakeBuilt> got, FakeBuilt expected) noexcept {
    return got.is_some() && static_cast<core::Option<FakeBuilt>&&>(got).expect("a record") == expected;
}

void each_node_is_last_in_first_out(TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_page();
    FakeTable const table{reservation, place_of(4)};
    FakeFresh fresh{.table = table};
    FakeStacks stacks{};
    FakeBuilt const first = fresh.take().expect("a fresh record");
    FakeBuilt const second = fresh.take().expect("a fresh record");
    FakeBuilt const third = fresh.take().expect("a fresh record");
    stacks.push(table.view(), kNodeZero, first);
    stacks.push(table.view(), kNodeZero, second);
    stacks.push(table.view(), kNodeOne, third);
    CRUCIBLE_TEST_ASSERT(test, is_record(stacks.pop(table.view(), kNodeZero), second));
    CRUCIBLE_TEST_ASSERT(test, is_record(stacks.pop(table.view(), kNodeZero), first));
    CRUCIBLE_TEST_ASSERT(test, stacks.pop(table.view(), kNodeZero).is_none());
    CRUCIBLE_TEST_ASSERT(test, is_record(stacks.pop(table.view(), kNodeOne), third));
    CRUCIBLE_TEST_ASSERT(test, stacks.pop(table.view(), kNodeOne).is_none());
    pass(test, "  each_node_is_last_in_first_out: PASSED\n");
}

using FakeClaim = alloc::RecordClaim<FakeRecord, FakeTag>;

// The claim of a claim result that holds one, with no check of its source.
[[nodiscard]] FakeClaim claim_of(core::Option<FakeClaim> claim) noexcept {
    return static_cast<core::Option<FakeClaim>&&>(claim).expect("the table gives a record");
}

void a_claim_takes_a_remote_orphan_only_at_a_full_table(TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_page();
    FakeTable const table{reservation, place_of(4)};
    FakeFresh fresh{.table = table};
    FakeStacks stacks{};
    auto const claim_on = [&](os::NumaNodeId node) noexcept {
        return alloc::claim_record(stacks, table.view(), fresh, node);
    };
    // A fresh table gives fresh records.
    FakeClaim const first = claim_of(claim_on(kNodeZero));
    FakeClaim const second = claim_of(claim_on(kNodeZero));
    CRUCIBLE_TEST_ASSERT(test, first.source == alloc::ClaimSource::fresh && second.source == alloc::ClaimSource::fresh);
    // The owner of the first record ended on node 1.  A claim on node 0 takes
    // a fresh record and not the remote orphan, and a claim on node 1 takes
    // the orphan.
    stacks.push(table.view(), kNodeOne, first.built);
    FakeClaim const third = claim_of(claim_on(kNodeZero));
    CRUCIBLE_TEST_ASSERT(test, third.source == alloc::ClaimSource::fresh);
    FakeClaim const adopted = claim_of(claim_on(kNodeOne));
    CRUCIBLE_TEST_ASSERT(test, adopted.source == alloc::ClaimSource::own_node_orphan && adopted.built == first.built);
    // The owner of the second record ended on node 1.  The last fresh record
    // goes first.  Then the table is full: a claim on node 0 takes the orphan
    // of node 1, and the next claim gets none.
    stacks.push(table.view(), kNodeOne, second.built);
    FakeClaim const last_fresh = claim_of(claim_on(kNodeZero));
    CRUCIBLE_TEST_ASSERT(test, last_fresh.source == alloc::ClaimSource::fresh);
    FakeClaim const remote = claim_of(claim_on(kNodeZero));
    CRUCIBLE_TEST_ASSERT(test, remote.source == alloc::ClaimSource::other_node_orphan && remote.built == second.built);
    CRUCIBLE_TEST_ASSERT(test, claim_on(kNodeZero).is_none());
    pass(test, "  a_claim_takes_a_remote_orphan_only_at_a_full_table: PASSED\n");
}

// The threads and the rounds of the stress, and the records of its table.
constexpr std::uint32_t kStressThreads = 8;
constexpr std::uint32_t kStressRounds = 20000;
constexpr std::size_t kStressRecords = 6;

// The shared state of the stress: the table, its fresh source, the stacks
// and the count of the double holds.
struct Stress {
    FakeTable const& table;
    FakeFresh fresh;
    FakeStacks stacks{};
    core::Atomic<std::uint32_t> double_holds{0};
};

// The body of the stress thread Index: it claims a record on the node of its
// parity, holds it, and gives it back on the node of the next parity.
template <std::uint32_t Index>
[[nodiscard]] auto stress_body(Stress& stress) noexcept {
    return [&stress] noexcept {
        for (std::uint32_t round = 0; round < kStressRounds; ++round) {
            os::NumaNodeId const node = (round + Index) % 2 == 0 ? kNodeZero : kNodeOne;
            core::Option<alloc::RecordClaim<FakeRecord, FakeTag>> claim =
                alloc::claim_record(stress.stacks, stress.table.view(), stress.fresh, node);
            if (claim.is_none()) continue;
            FakeBuilt const built =
                static_cast<core::Option<alloc::RecordClaim<FakeRecord, FakeTag>>&&>(claim).expect("a claim").built;
            auto record = stress.table.view().at(built);
            if (record->holder.exchange_acq_rel(Index + 1) != 0) {
                static_cast<void>(stress.double_holds.fetch_add_acq_rel(1));
            }
            record->holder.store_release(0);
            stress.stacks.push(stress.table.view(), node == kNodeZero ? kNodeOne : kNodeZero, built);
        }
    };
}

template <std::uint32_t... Indexes>
struct ThreadList {};
template <std::uint32_t Count>
using thread_list_t = ThreadList<__integer_pack(Count)...>;

template <std::uint32_t... Indexes>
void run_stress(Stress& stress, ThreadList<Indexes...> /*threads*/) noexcept {
    ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                         TestRunnerCtx{::foundation::effects::testing::test()},
                                         "the stacks and the table under test are the state of the run",
                                         ::fixy::thread::ThreadOptions{}, stress_body<Indexes>(stress)...)
        .expect("the thread door starts the stress threads");
}

void threads_never_hold_one_record_two_times(TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_page();
    FakeTable const table{reservation, place_of(kStressRecords)};
    Stress stress{.table = table, .fresh = FakeFresh{.table = table}};
    run_stress(stress, thread_list_t<kStressThreads>{});
    std::size_t held = 0;
    while (stress.stacks.pop(table.view(), kNodeZero).is_some()) {
        ++held;
    }
    while (stress.stacks.pop(table.view(), kNodeOne).is_some()) {
        ++held;
    }
    CRUCIBLE_TEST_ASSERT(test, stress.double_holds.load_acquire() == 0 && held == kStressRecords);
    pass(test, "  threads_never_hold_one_record_two_times: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    each_node_is_last_in_first_out(test);
    a_claim_takes_a_remote_orphan_only_at_a_full_table(test);
    threads_never_hold_one_record_two_times(test);
    pass(test, "test_alloc_orphans: PASSED\n");
    return 0;
}
