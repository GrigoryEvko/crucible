// Tests of foundation/alloc/RecordLease.h.
//
//   - A mint starts a life from the start state, each admitted edge moves
//     the state word, and the end of the life steps the generation and puts
//     the record back to the start state.  A second life starts at the next
//     generation, and the CheckedBuilt of the first life reads as ended.
//   - The edge with a proof takes the proof.
//   - In a child process, a mint on a record that a lease holds ends the
//     process: the state word is no start state.
//   - A parked lease resumes from its record in its state at its generation.
//     In a child process, a resume in another state ends the process, and so
//     does the edge of the later of two resumes of one parked lease.
//   - Two threads run lives on disjoint records of one table at one time.
//     The ThreadSanitizer build runs it with no suppression.

#include <foundation/alloc/RecordLease.h>
#include <foundation/alloc/RecordTable.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Transfer.h>
#include <foundation/core/TypeParts.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;

// The states of a sample: free, held by its owner, and spent.
struct Free final {};
struct[[= ::foundation::transfer::not_sendable{}]] Held final {};
struct[[= ::foundation::transfer::sendable{}]] Spent final {};

// The proof of the edge from Held to Spent.
class NothingLive final {
public:
    [[nodiscard]] static NothingLive census() noexcept { return NothingLive{}; }

private:
    constexpr NothingLive() noexcept = default;
};

struct Sample;

// The tag of the table of the samples, with its states and its edges.
struct SampleTag final {
    using states = alloc::StateList<Free, Held, Spent>;
    using edges =
        alloc::EdgeList<alloc::Edge<Free, Held>, alloc::Edge<Held, Spent, NothingLive>, alloc::Edge<Spent, Free>>;
};

struct Sample final {
    alloc::LeaseCell<SampleTag> cell{};
    std::uint64_t value = 0;

    [[nodiscard]] alloc::LeaseCell<SampleTag>& state() noexcept { return cell; }
    [[nodiscard]] alloc::LiveGeneration live_generation() const noexcept { return cell.live_generation(); }
};

using Table = alloc::RecordTable<Sample, SampleTag>;
using SampleBuilt = alloc::Built<Sample, SampleTag>;

constexpr std::size_t kRecords = 64;
constexpr std::size_t kStep = std::size_t{64} << 10;
constexpr std::size_t kLives = 2000;

[[nodiscard]] os::Reservation fresh_reservation() noexcept {
    return os::reserve(core::ByteCount{kStep}, os::ReserveAlignment::page)
        .expect("the host reserves the section of the test");
}

[[nodiscard]] alloc::RecordPlace place_of_test() noexcept {
    return alloc::RecordPlace{core::ByteCount{std::size_t{0}}, core::ElementCount{kRecords}, core::ByteCount{kStep}};
}

[[nodiscard]] SampleBuilt build_at(Table const& table, std::size_t index) noexcept {
    alloc::RecordIndex const record{core::wrapping_narrow<std::uint32_t>(index)};
    table.commit_through(record).expect("the host commits a record of the test");
    return table.build(record);
}

// The key of the mint, the park and the resume of a lease.  It holds the one
// use of the key in the test.
[[nodiscard]] auto lease_key() noexcept { return alloc::detail::RecordLeaseKey{}; }

// The first edge of a life of the record, from Free to Held.
[[nodiscard]] alloc::RecordLease<Sample, SampleTag, Held> lease_held(alloc::RecordView<Sample, SampleTag> view,
                                                                     SampleBuilt built) noexcept {
    return alloc::mint_record_lease<Held>(lease_key(), view, built);
}

// One life of the record: from Free to Held to Spent and back to Free.
void run_one_life(alloc::RecordView<Sample, SampleTag> view, SampleBuilt built) noexcept {
    alloc::RecordLease<Sample, SampleTag, Spent> spent = lease_held(view, built).to<Spent>(NothingLive::census());
    std::move(spent).end();
}

void each_edge_moves_the_state_word(TestRunnerCtx const& test) {
    os::Reservation reservation = fresh_reservation();
    Table table{reservation, place_of_test()};
    SampleBuilt const built = build_at(table, 3);
    alloc::RecordView<Sample, SampleTag> const view = table.view();
    Sample& record = *view.at(built);
    CRUCIBLE_TEST_ASSERT(test, record.cell.is_in<Free>() && record.live_generation() == alloc::LiveGeneration{0U});
    alloc::CheckedBuilt<Sample, SampleTag> const first_life = view.checked(built);

    alloc::RecordLease<Sample, SampleTag, Held> held = lease_held(view, built);
    CRUCIBLE_TEST_ASSERT(test, record.cell.is_in<Held>() && held.built() == built);
    alloc::RecordLease<Sample, SampleTag, Spent> spent = std::move(held).to<Spent>(NothingLive::census());
    CRUCIBLE_TEST_ASSERT(test, record.cell.is_in<Spent>() && spent.generation() == alloc::LiveGeneration{0U});
    std::move(spent).end();
    CRUCIBLE_TEST_ASSERT(test, record.cell.is_in<Free>() && record.live_generation() == alloc::LiveGeneration{1U});
    CRUCIBLE_TEST_ASSERT(test, view.check(first_life).is_none());

    alloc::RecordLease<Sample, SampleTag, Held> second = lease_held(view, built);
    CRUCIBLE_TEST_ASSERT(test, second.generation() == alloc::LiveGeneration{1U});
    std::move(second).to<Spent>(NothingLive::census()).end();
    pass(test, "  each_edge_moves_the_state_word: PASSED\n");
}

void held_record_refuses_a_second_lease(TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            os::Reservation reservation = fresh_reservation();
            Table table{reservation, place_of_test()};
            SampleBuilt const built = build_at(table, 5);
            alloc::RecordLease<Sample, SampleTag, Held> first = lease_held(table.view(), built);
            alloc::RecordLease<Sample, SampleTag, Held> second = lease_held(table.view(), built);
            std::move(first).to<Spent>(NothingLive::census()).end();
            std::move(second).to<Spent>(NothingLive::census()).end();
        },
        core::TextView{"foundation: fatal: the state word of a record holds another state or another life than its "
                       "lease: a door wrote the state behind the lease"});
    pass(test, "  held_record_refuses_a_second_lease: PASSED\n");
}

// A parked lease waits in its record with no holder, and the resume gives it
// back in its state at its generation.
void parked_lease_resumes_from_its_record(TestRunnerCtx const& test) {
    os::Reservation reservation = fresh_reservation();
    Table table{reservation, place_of_test()};
    SampleBuilt const built = build_at(table, 7);
    alloc::RecordView<Sample, SampleTag> const view = table.view();
    Sample& record = *view.at(built);
    lease_held(view, built).to<Spent>(NothingLive::census()).park(lease_key());
    CRUCIBLE_TEST_ASSERT(test, record.cell.is_in<Spent>() && record.live_generation() == alloc::LiveGeneration{0U});
    alloc::RecordLease<Sample, SampleTag, Spent> resumed = alloc::resume_record_lease<Spent>(lease_key(), view, built);
    CRUCIBLE_TEST_ASSERT(test, resumed.built() == built && resumed.generation() == alloc::LiveGeneration{0U});
    std::move(resumed).end();
    CRUCIBLE_TEST_ASSERT(test, record.cell.is_in<Free>() && record.live_generation() == alloc::LiveGeneration{1U});
    pass(test, "  parked_lease_resumes_from_its_record: PASSED\n");
}

// A resume that names another state than the parked one ends the process: no
// lease of that state waits in the record.
void resume_in_another_state_dies(TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            os::Reservation reservation = fresh_reservation();
            Table table{reservation, place_of_test()};
            SampleBuilt const built = build_at(table, 9);
            lease_held(table.view(), built).park(lease_key());
            alloc::resume_record_lease<Spent>(lease_key(), table.view(), built).end();
        },
        core::TextView{"foundation: fatal: the state word of a record holds another state than the parked lease "
                       "that a resume names: no lease of that state waits in the record"});
    pass(test, "  resume_in_another_state_dies: PASSED\n");
}

// Two resumes of one parked lease give two values, and the edge of the later
// one finds the word that the first one wrote and ends the process.
void second_resume_dies_at_its_edge(TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            os::Reservation reservation = fresh_reservation();
            Table table{reservation, place_of_test()};
            SampleBuilt const built = build_at(table, 11);
            lease_held(table.view(), built).park(lease_key());
            alloc::RecordLease<Sample, SampleTag, Held> first =
                alloc::resume_record_lease<Held>(lease_key(), table.view(), built);
            alloc::RecordLease<Sample, SampleTag, Held> second =
                alloc::resume_record_lease<Held>(lease_key(), table.view(), built);
            std::move(first).to<Spent>(NothingLive::census()).end();
            std::move(second).to<Spent>(NothingLive::census()).end();
        },
        core::TextView{"foundation: fatal: the state word of a record holds another state or another life than its "
                       "lease: a door wrote the state behind the lease"});
    pass(test, "  second_resume_dies_at_its_edge: PASSED\n");
}

// Builds the record of the index and runs kLives lives on it.  True when the
// record counts each life and is free after the last one.
[[nodiscard]] bool run_lives_on(Table const& table, std::size_t index) noexcept {
    SampleBuilt const built = build_at(table, index);
    alloc::RecordView<Sample, SampleTag> const view = table.view();
    for (std::size_t life = 0; life < kLives; ++life) {
        run_one_life(view, built);
    }
    alloc::LiveGeneration const lives{core::wrapping_narrow<std::uint32_t>(kLives)};
    return view.at(built)->live_generation() == lives && view.at(built)->cell.is_in<Free>();
}

// The table that two threads share, over a reservation of its own.  A body of a
// thread door captures no object that can keep a borrow of a caller (the stores of
// a body of fixy/os/ThreadTasks.h), and a reservation holds an address.  This
// class owns both objects, and no door of it takes or gives a borrow, which the
// compiler checks (synchronized_by_proof of foundation/core/TypeParts.h).
class[[= ::foundation::transfer::synchronized{}]][[= core::synchronized_by_proof{}]] SharedTable final {
    os::Reservation reservation_ = fresh_reservation();
    Table const table_{reservation_, place_of_test()};

public:
    [[nodiscard]] bool run_lives(std::size_t index) const noexcept { return run_lives_on(table_, index); }
};

// Each thread builds the record of its own index, the records 0 and 1 side by
// side, and runs its lives on it.  A Built is not sendable, so each thread
// builds its own and reads its record after its last life.
void two_threads_run_lives_on_disjoint_records(TestRunnerCtx const& test) {
    SharedTable const table{};
    auto const lives_of = [&table](std::size_t index) noexcept {
        return [&table, index]() noexcept { return table.run_lives(index); };
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, lives_of(0), lives_of(1))
                            .expect("the host starts the threads of the test");
    CRUCIBLE_TEST_ASSERT(test, values.at(::fixy::index<0>()) && values.at(::fixy::index<1>()));
    pass(test, "  two_threads_run_lives_on_disjoint_records: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    each_edge_moves_the_state_word(test);
    held_record_refuses_a_second_lease(test);
    parked_lease_resumes_from_its_record(test);
    resume_in_another_state_dies(test);
    second_resume_dies_at_its_edge(test);
    two_threads_run_lives_on_disjoint_records(test);
    pass(test, "test_alloc_record_lease: PASSED\n");
    return 0;
}
