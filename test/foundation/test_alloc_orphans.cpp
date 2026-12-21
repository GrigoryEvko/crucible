// The orphan stacks of foundation/alloc/Orphans.h over a small table of fake
// records, on two nodes.
//
//   - Each node has its own stack, last in first out.
//   - The order of a claim on a table of four records: an orphan of the node
//     first, then a fresh record, and an orphan of another node only when the
//     table holds no fresh record.  A full table with no orphan gives none.
//   - Eight threads claim and give back records of a table of six records on
//     two nodes.  No record has two holders at one time, and after the run
//     the stacks hold each built record once.  A thread builds a record only
//     when it finds its own stack empty.  A thread that runs alone claims
//     again, on its next node, the record that it gave to that node in the
//     round before.  So a loaded host builds fewer than six records, and the
//     check reads the count of the fresh claims.
//   - Six threads share a full table of six records, which all start on node
//     0.  Three threads claim on node 0 and three on node 1, and each record
//     goes back to node 0.  A thread holds one record at most, so the stack of
//     node 0 is never empty.  Thus each claim on node 1 takes a record of the
//     other node, on each host and at each load.

#include <foundation/alloc/Orphans.h>
#include <foundation/alloc/RecordTable.h>
#include <foundation/alloc/Records.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/List.h>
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

// The threads of the run on one stack: one for each record, so a thread that
// holds no record always finds one in the stack.
constexpr std::uint32_t kOneStackThreads = kStressRecords;
constexpr std::uint32_t kOneStackClaimsOfNode = kOneStackThreads / 2 * kStressRounds;

// The shared state of the stress: the table, its fresh source, the stacks,
// the count of the double holds, and the facts that a failed run reports.
// The facts are the claims of each source and the rounds that the threads
// ended.  The first double hold also keeps its record and its source, the
// thread that found the record held, and the thread that held it.
struct Stress {
    FakeTable const& table;
    FakeFresh fresh;
    std::uint32_t planned_rounds{0};
    FakeStacks stacks{};
    core::Atomic<std::uint32_t> double_holds{0};
    core::Atomic<std::uint32_t> own_node_claims{0};
    core::Atomic<std::uint32_t> fresh_claims{0};
    core::Atomic<std::uint32_t> other_node_claims{0};
    core::Atomic<std::uint32_t> ended_rounds{0};
    core::Atomic<bool> has_first_double_hold{false};
    core::Atomic<std::uint32_t> first_double_record{0};
    core::Atomic<std::uint32_t> first_double_thread{0};
    core::Atomic<std::uint32_t> first_double_holder{0};
    core::Atomic<std::uint32_t> first_double_source{0};
};

// Counts one claim of the source.
void count_claim(Stress& stress, alloc::ClaimSource source) noexcept {
    switch (source) {
        case alloc::ClaimSource::own_node_orphan:
            static_cast<void>(stress.own_node_claims.fetch_add_acq_rel(1));
            return;
        case alloc::ClaimSource::fresh:
            static_cast<void>(stress.fresh_claims.fetch_add_acq_rel(1));
            return;
        case alloc::ClaimSource::other_node_orphan:
            static_cast<void>(stress.other_node_claims.fetch_add_acq_rel(1));
            return;
        default:
            core::fatal("a claim of the orphan stacks has no source");
    }
}

// Counts one double hold, and keeps the facts of the first one.
void note_double_hold(Stress& stress, FakeBuilt built, std::uint32_t thread, std::uint32_t holder,
                      alloc::ClaimSource source) noexcept {
    static_cast<void>(stress.double_holds.fetch_add_acq_rel(1));
    if (stress.has_first_double_hold.exchange_acq_rel(true)) return;
    stress.first_double_record.store_release(built.index().raw());
    stress.first_double_thread.store_release(thread);
    stress.first_double_holder.store_release(holder);
    stress.first_double_source.store_release(static_cast<std::uint32_t>(source));
}

// One round of a stress thread: it claims a record on the node, holds it, and
// gives it back on the node of the return.  A claim that gets no record ends
// the round.
void claim_and_give_back(Stress& stress, os::NumaNodeId node, os::NumaNodeId return_node,
                         std::uint32_t thread) noexcept {
    core::Option<FakeClaim> claim = alloc::claim_record(stress.stacks, stress.table.view(), stress.fresh, node);
    if (claim.is_none()) return;
    FakeClaim const claimed = claim_of(static_cast<core::Option<FakeClaim>&&>(claim));
    count_claim(stress, claimed.source);
    auto record = stress.table.view().at(claimed.built);
    std::uint32_t const holder = record->holder.exchange_acq_rel(thread);
    if (holder != 0) note_double_hold(stress, claimed.built, thread, holder, claimed.source);
    record->holder.store_release(0);
    stress.stacks.push(stress.table.view(), return_node, claimed.built);
}

// The body of the stress thread Index: it claims a record on the node of its
// parity, and gives it back on the node of the next parity.
template <std::uint32_t Index>
[[nodiscard]] auto stress_body(Stress& stress) noexcept {
    return [&stress] noexcept {
        for (std::uint32_t round = 0; round < kStressRounds; ++round) {
            bool const is_on_zero = (round + Index) % 2 == 0;
            claim_and_give_back(stress, is_on_zero ? kNodeZero : kNodeOne, is_on_zero ? kNodeOne : kNodeZero,
                                Index + 1);
        }
        static_cast<void>(stress.ended_rounds.fetch_add_acq_rel(kStressRounds));
    };
}

// The body of the thread Index of the run on one stack: it claims a record on
// the node of the parity of Index, and gives it back on node 0.
template <std::uint32_t Index>
[[nodiscard]] auto one_stack_body(Stress& stress) noexcept {
    return [&stress] noexcept {
        for (std::uint32_t round = 0; round < kStressRounds; ++round) {
            claim_and_give_back(stress, Index % 2 == 0 ? kNodeZero : kNodeOne, kNodeZero, Index + 1);
        }
        static_cast<void>(stress.ended_rounds.fetch_add_acq_rel(kStressRounds));
    };
}

template <std::uint32_t... Indexes>
struct ThreadList {};
template <std::uint32_t Count>
using thread_list_t = ThreadList<__integer_pack(Count)...>;

// Runs each body on its own thread, and joins the threads.
template <typename... Bodies>
void run_threads(Bodies... bodies) noexcept {
    ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                         TestRunnerCtx{::foundation::effects::testing::test()},
                                         "the stacks and the table under test are the state of the run",
                                         ::fixy::thread::ThreadOptions{}, static_cast<Bodies&&>(bodies)...)
        .expect("the thread door starts the stress threads");
}

template <std::uint32_t... Indexes>
void run_stress(Stress& stress, ThreadList<Indexes...> /*threads*/) noexcept {
    run_threads(stress_body<Indexes>(stress)...);
}

template <std::uint32_t... Indexes>
void run_on_one_stack(Stress& stress, ThreadList<Indexes...> /*threads*/) noexcept {
    run_threads(one_stack_body<Indexes>(stress)...);
}

// The most records that the count after the stress reads from one stack.  A
// stack with a cycle gives each record again, so the read stops there.
constexpr std::size_t kMaxCountedRecords = 4 * kStressRecords;

// The indexes of the records of one stack, in the order of the pops.
using CountedRecords = core::FixedList<std::uint32_t, kMaxCountedRecords>;

// The records of the stack of the node, in the order of the pops, up to
// kMaxCountedRecords.
[[nodiscard]] CountedRecords pop_each_record(Stress& stress, os::NumaNodeId node) noexcept {
    CountedRecords records{};
    while (records.size() < kMaxCountedRecords) {
        core::Option<FakeBuilt> popped = stress.stacks.pop(stress.table.view(), node);
        if (popped.is_none()) break;
        static_cast<void>(
            records.append(static_cast<core::Option<FakeBuilt>&&>(popped).expect("a record").index().raw())
                .expect("the list holds kMaxCountedRecords records"));
    }
    return records;
}

// The count of the times that the record of the index is in the two lists.
// Complexity: linear in the records of the lists.
[[nodiscard]] std::uint32_t times_in_stacks(std::uint32_t index, CountedRecords const& node_zero,
                                            CountedRecords const& node_one) noexcept {
    std::uint32_t times = 0;
    for (std::uint32_t const record : node_zero.view()) {
        if (record == index) ++times;
    }
    for (std::uint32_t const record : node_one.view()) {
        if (record == index) ++times;
    }
    return times;
}

// True when the two stacks hold each built record once and no other record.
// The fresh source builds the records in the order of their indexes from
// zero.  So the built records are the indexes below the count of the fresh
// claims.  Complexity: linear in the records of the table times the records
// of the lists.
[[nodiscard]] bool holds_each_built_record_once(std::uint32_t built, CountedRecords const& node_zero,
                                                CountedRecords const& node_one) noexcept {
    if (node_zero.size() + node_one.size() != built) return false;
    for (std::uint32_t index = 0; index < kStressRecords; ++index) {
        std::uint32_t const wanted = index < built ? 1 : 0;
        if (times_in_stacks(index, node_zero, node_one) != wanted) return false;
    }
    return true;
}

// Reports the facts of a run whose stacks or holds were wrong: the claims of
// each source, the rounds that the threads ended, the first double hold, and
// the records of each stack after the run.
void report_failed_stress(Stress const& stress, CountedRecords const& node_zero,
                          CountedRecords const& node_one) noexcept {
    ::fixy::report(::fixy::Sink::Err,
                   "  stress: {} double holds, {} records in the stacks, of {} built.  The claims: {} of the own "
                   "node, {} fresh, {} of the other node.  The threads ended {} of {} rounds.  The stride of a "
                   "record is {} bytes.\n",
                   stress.double_holds.load_acquire(), node_zero.size() + node_one.size(),
                   stress.fresh_claims.load_acquire(), stress.own_node_claims.load_acquire(),
                   stress.fresh_claims.load_acquire(), stress.other_node_claims.load_acquire(),
                   stress.ended_rounds.load_acquire(), stress.planned_rounds,
                   alloc::RecordView<FakeRecord, FakeTag>::kStride);
    if (stress.has_first_double_hold.load_acquire()) {
        ::fixy::report(::fixy::Sink::Err,
                       "  stress: the first double hold: the thread {} claimed the record {} from the source {}, "
                       "and the thread {} held it\n",
                       stress.first_double_thread.load_acquire(), stress.first_double_record.load_acquire(),
                       stress.first_double_source.load_acquire(), stress.first_double_holder.load_acquire());
    }
    for (std::uint32_t const index : node_zero.view()) {
        ::fixy::report(::fixy::Sink::Err, "  stress: the stack of node 0 holds the record {}\n", index);
    }
    for (std::uint32_t const index : node_one.view()) {
        ::fixy::report(::fixy::Sink::Err, "  stress: the stack of node 1 holds the record {}\n", index);
    }
}

void threads_never_hold_one_record_two_times(TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_page();
    FakeTable const table{reservation, place_of(kStressRecords)};
    Stress stress{.table = table, .fresh = FakeFresh{.table = table}, .planned_rounds = kStressThreads * kStressRounds};
    run_stress(stress, thread_list_t<kStressThreads>{});
    CountedRecords const node_zero = pop_each_record(stress, kNodeZero);
    CountedRecords const node_one = pop_each_record(stress, kNodeOne);
    bool const has_no_double_hold = stress.double_holds.load_acquire() == 0;
    bool const holds_each_record_once =
        holds_each_built_record_once(stress.fresh_claims.load_acquire(), node_zero, node_one);
    if (!has_no_double_hold || !holds_each_record_once) report_failed_stress(stress, node_zero, node_one);
    CRUCIBLE_TEST_ASSERT(test, has_no_double_hold);
    CRUCIBLE_TEST_ASSERT(test, holds_each_record_once);
    pass(test, "  threads_never_hold_one_record_two_times: PASSED\n");
}

void a_full_table_gives_each_claim_of_an_empty_node_from_the_other_node(TestRunnerCtx const& test) {
    os::Reservation reservation = reserve_page();
    FakeTable const table{reservation, place_of(kStressRecords)};
    Stress stress{
        .table = table, .fresh = FakeFresh{.table = table}, .planned_rounds = kOneStackThreads * kStressRounds};
    for (std::size_t built = 0; built < kStressRecords; ++built) {
        stress.stacks.push(table.view(), kNodeZero, stress.fresh.take().expect("a fresh record"));
        count_claim(stress, alloc::ClaimSource::fresh);
    }
    run_on_one_stack(stress, thread_list_t<kOneStackThreads>{});
    CountedRecords const node_zero = pop_each_record(stress, kNodeZero);
    CountedRecords const node_one = pop_each_record(stress, kNodeOne);
    std::uint32_t const own_claims = stress.own_node_claims.load_acquire();
    std::uint32_t const other_claims = stress.other_node_claims.load_acquire();
    bool const has_no_double_hold = stress.double_holds.load_acquire() == 0;
    bool const has_each_claim = own_claims == kOneStackClaimsOfNode && other_claims == kOneStackClaimsOfNode;
    bool const holds_each_record_once =
        holds_each_built_record_once(stress.fresh_claims.load_acquire(), node_zero, node_one);
    if (!has_no_double_hold || !has_each_claim || !holds_each_record_once) {
        report_failed_stress(stress, node_zero, node_one);
    }
    CRUCIBLE_TEST_ASSERT(test, has_no_double_hold);
    CRUCIBLE_TEST_ASSERT(test, has_each_claim);
    CRUCIBLE_TEST_ASSERT(test, holds_each_record_once);
    ::fixy::report(::fixy::Sink::Out, "  one stack: {} claims of its own node, {} claims of the other node\n",
                   own_claims, other_claims);
    pass(test, "  a_full_table_gives_each_claim_of_an_empty_node_from_the_other_node: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    each_node_is_last_in_first_out(test);
    a_claim_takes_a_remote_orphan_only_at_a_full_table(test);
    threads_never_hold_one_record_two_times(test);
    a_full_table_gives_each_claim_of_an_empty_node_from_the_other_node(test);
    pass(test, "test_alloc_orphans: PASSED\n");
    return 0;
}
