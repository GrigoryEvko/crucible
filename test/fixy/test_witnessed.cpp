// The witnessed deref: a borrow that names what has to be presented
// before it can be read.
//
// A View borrows a run of elements, and it leaves WHEN it may be read to
// lexical scope.  That is the whole of what Rust gives.  The cells below
// stand on the two obligations this tree can state instead: a protocol
// position, and an effect row.
//
// Each cell is a pair.  The read that is admitted is shown to reach the
// bytes, and the neighbouring read that is refused is shown to be
// refused, because a gate that admitted everything would pass the first
// half of every cell.

#include <fixy/session/Witnessed.h>

#include <fixy/Ctx.h>
#include <fixy/OwnedRegion.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <foundation/effects/Effect.h>

#include <fixy/Core.h>
#include <fixy/check/Check.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace eff = ::foundation::effects;
namespace s = ::fixy::session;

namespace {

using ::fixy::check::pass;

// ── The two obligations, and what discharges each ────────────────────

// The region of the cell of the effect comes from a region scope door.  A
// region scope door mints the tokens of Cache.
struct Cache {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};
struct Spilled {
    using permission_row = eff::Row<eff::Effect::IO>;
};

using FgCtx = eff::Ctx<eff::ctx_cap::Fg, eff::Row<>>;
using IoCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO>>;

struct Ping {
    int value = 0;
};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int last_sent = 0;
};
struct OtherWire {
    int last_sent = 0;
};

using Sending = s::Send<Ping, s::End>;
using Looping = s::Loop<s::Send<Ping, s::Continue>>;

// A handle that keeps the count of the iterations of its loops answers
// iteration_count().
template <typename Handle>
concept CountsIterations = requires(Handle const& handle) { handle.iteration_count(); };

// A handle outside each loop keeps no count: no step of its session reaches
// its type again, so the type tells its time, and the witness reads only
// the record and its generation.  A handle in a loop keeps the count.
using SendingHandle = s::SessionHandle<Sending, Wire>;
using SentHandle = s::SessionHandle<s::End, Wire>;
using LoopingHandle = decltype(s::mint_session<Looping>(std::declval<::fixy::TestRunnerCtx const&>(), Wire{}));
static_assert(!CountsIterations<SendingHandle> && !SendingHandle::keeps_iteration_count);
static_assert(!std::is_same_v<SendingHandle, SentHandle>, "a step of a protocol with no loop changes the type");
static_assert(CountsIterations<LoopingHandle> && LoopingHandle::keeps_iteration_count);
static_assert(sizeof(SendingHandle) + sizeof(std::uint64_t) == sizeof(s::SessionHandle<Sending, Wire, Looping>),
              "the count of the iterations is the only member that a loop adds to a handle");

// Only a Continue gives a handle its type again, so the count adds one for
// each iteration and none for each other step.  The loop below sends two
// pings in each iteration.
using LoopingTwice = s::Loop<s::Send<Ping, s::Send<Ping, s::Continue>>>;

constexpr auto send_ping = [](Wire& wire, Ping& ping) noexcept {
    wire.last_sent = ping.value;
    return true;
};

// The elements that each protocol cell borrows.
::fixy::FixedArray<std::uint64_t, 3> protocol_storage{5, 6, 7};

// The borrow of the type-level cells.
using StorageView = ::fixy::View<std::uint64_t>;

// The element at position of a read, or a value that no cell stores.
[[nodiscard]] std::uint64_t element_of(::fixy::View<std::uint64_t const> read, std::size_t position) noexcept {
    std::uint64_t element = ~std::uint64_t{0};
    for (auto const found : read.get(position)) {
        element = *found;
    }
    return element;
}

// The question every cell asks of the gate, written once.
template <typename Wit, typename Presented>
concept CanDeref = requires(Wit const& witnessed, Presented const& presented) { deref(witnessed, presented); };

// A requires-expression in a non-template context is checked where it
// is written rather than answered, so the accessor question lives in a
// concept too.
template <typename Wit>
concept HasBareAccessor = requires(Wit const& w) { w.size(); } || requires(Wit const& w) { w.get(std::size_t{0}); }
                       || requires(Wit const& w) { w.begin(); };

// ── EFFECT ───────────────────────────────────────────────────────────

void test_a_row_witnessed_borrow_reads_under_a_context_that_admits_it(::fixy::TestRunnerCtx const& test) {
    FgCtx ctx = eff::testing::foreground();
    auto const storage = ::fixy::with_region<Cache>(
        ::fixy::mint_heap_array_with<std::uint64_t>(
            eff::testing::test().alloc, ::fixy::HeapCount<std::uint64_t>::constant<4>(),
            [](std::size_t position) noexcept { return std::uint64_t{2 * (position + 1)}; }),
        [&test, &ctx](auto region) noexcept {
            auto borrow = ::fixy::mint_borrowed(region);
            auto witnessed = ::fixy::session::mint_witnessed_under<Cache>(borrow);

            // The obligation is the row of the tag that the caller names.
            static_assert(
                std::is_same_v<typename decltype(witnessed)::witness_type, ::fixy::session::witness::UnderRow<Cache>>);

            auto read = deref(witnessed, ctx);
            CRUCIBLE_TEST_ASSERT(test, read.size() == 4);
            CRUCIBLE_TEST_ASSERT(test, element_of(read, 0) == 2);
            CRUCIBLE_TEST_ASSERT(test, element_of(read, 3) == 8);

            std::uint64_t sum = 0;
            for (std::uint64_t value : read)
                sum += value;
            CRUCIBLE_TEST_ASSERT(test, sum == 20);
            return region;
        });
    CRUCIBLE_TEST_ASSERT(test, storage.size() == 4);
}

void test_a_context_that_refuses_the_row_refuses_the_read() {
    using CacheWitnessed = ::fixy::session::Witnessed<StorageView, ::fixy::session::witness::UnderRow<Cache>>;
    using SpilledWitnessed = ::fixy::session::Witnessed<StorageView, ::fixy::session::witness::UnderRow<Spilled>>;

    // A region whose tag costs nothing is read from anywhere.  One whose
    // tag says IO is read only where IO is permitted, and the refusal is
    // the same Subrow test a lend from the permission pool already runs.
    static_assert(CanDeref<CacheWitnessed, FgCtx>);
    static_assert(!CanDeref<SpilledWitnessed, FgCtx>, "a foreground context does not admit a spilled region");
    static_assert(CanDeref<SpilledWitnessed, IoCtx>, "and a context that carries IO does");
}

// ── TEMPORAL ─────────────────────────────────────────────────────────

void test_a_protocol_witnessed_borrow_reads_while_the_session_is_there(::fixy::TestRunnerCtx const& test) {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto handle = s::mint_session<Sending>(ctx, Wire{});
    auto borrow = protocol_storage.view();
    auto witnessed = ::fixy::session::mint_witnessed_at(handle, borrow);

    static_assert(
        std::is_same_v<decltype(witnessed)::witness_type, ::fixy::session::witness::AtProtocol<decltype(handle)>>,
        "the witness names the full type of the handle");

    auto read = deref(witnessed, handle);
    CRUCIBLE_TEST_ASSERT(test, read.size() == 3);
    CRUCIBLE_TEST_ASSERT(test, element_of(read, 1) == 6);

    // Advancing the session consumes the handle and hands back one at
    // the next position.  The borrow's witness names the old handle, so
    // the new handle does not discharge it.
    auto at_end = std::move(handle).send(Ping{11}, [](Wire& wire, Ping& ping) noexcept {
        wire.last_sent = ping.value;
        return true;
    });
    static_assert(!CanDeref<decltype(witnessed), decltype(at_end)>,
                  "a handle one step on is not a handle at the position the borrow was minted at");

    Wire closed = std::move(at_end).close();
    CRUCIBLE_TEST_ASSERT(test, closed.last_sent == 11);
}

void test_the_position_is_the_witness_and_not_the_spelling() {
    using AtSend = s::SessionHandle<Sending, Wire>;
    using AtEnd = s::SessionHandle<s::End, Wire>;
    using AtSendOtherWire = s::SessionHandle<Sending, OtherWire>;
    using Witnessed = ::fixy::session::Witnessed<StorageView, ::fixy::session::witness::AtProtocol<AtSend>>;

    static_assert(CanDeref<Witnessed, AtSend>);
    static_assert(!CanDeref<Witnessed, AtEnd>, "the same handle spelling at another position is another witness");
    static_assert(!CanDeref<Witnessed, AtSendOtherWire>, "a session over another Resource is another session");

    // The handle being linear is what makes that refusal worth
    // something: a copy would leave a witness behind at every step the
    // session took.
    static_assert(!std::is_copy_constructible_v<AtSend>);
    static_assert(!std::is_copy_assignable_v<AtSend>);
}

// ── TEMPORAL at run time ─────────────────────────────────────────────
//
// Two handles of one type pass the gate of the type: two sessions of one
// shape, or one session before and after a loop iteration.  The carrier
// keeps the time of the handle of the mint, and a read against a handle
// of another time ends the process with Witness_Stale.  Each such read runs
// in a child through expect_dies of the Check family.

constexpr ::fixy::TextView kStale{"fixy::session: diagnostic [Witness_Stale]"};

void test_a_witness_refuses_another_session_of_the_same_type(::fixy::TestRunnerCtx const& test) {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto first = s::mint_session<Sending>(ctx, Wire{});
    auto second = s::mint_session<Sending>(ctx, Wire{});
    static_assert(std::is_same_v<decltype(first), decltype(second)>);
    auto witnessed = ::fixy::session::mint_witnessed_at(first, protocol_storage.view());

    CRUCIBLE_TEST_ASSERT(test, deref(witnessed, first).size() == 3);
    auto const& presented = second;
    ::fixy::check::expect_dies(
        test, [&witnessed, &presented] noexcept { static_cast<void>(deref(witnessed, presented)); }, kStale);

    static_cast<void>(std::move(first).send(Ping{1}, send_ping).close());
    static_cast<void>(std::move(second).send(Ping{2}, send_ping).close());
}

void test_a_witness_refuses_the_same_session_after_a_loop_iteration(::fixy::TestRunnerCtx const& test) {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Looping>(ctx, Wire{});
    auto witnessed = ::fixy::session::mint_witnessed_at(head, protocol_storage.view());
    CRUCIBLE_TEST_ASSERT(test, deref(witnessed, head).size() == 3);

    head = std::move(head).send(Ping{3}, send_ping);
    static_assert(CanDeref<decltype(witnessed), decltype(head)>, "a loop iteration gives the handle its type again");
    auto const& presented = head;
    ::fixy::check::expect_dies(
        test, [&witnessed, &presented] noexcept { static_cast<void>(deref(witnessed, presented)); }, kStale);

    std::move(head).detach(s::detach_reason::InfiniteLoopProtocol{});
}

// Two iterations of a loop of two sends add two to the count, and the step
// inside an iteration adds none.  A witness of the head still refuses the
// head after one iteration.
void test_the_count_adds_one_for_each_iteration(::fixy::TestRunnerCtx const& test) {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<LoopingTwice>(ctx, Wire{});
    const std::uint64_t minted = head.iteration_count();
    auto witnessed = ::fixy::session::mint_witnessed_at(head, protocol_storage.view());
    auto middle = std::move(head).send(Ping{1}, send_ping);
    const std::uint64_t in_the_middle = middle.iteration_count();
    head = std::move(middle).send(Ping{2}, send_ping);
    const std::uint64_t after_one = head.iteration_count();
    head = std::move(head).send(Ping{3}, send_ping).send(Ping{4}, send_ping);
    const std::uint64_t after_two = head.iteration_count();
    auto const& presented = head;
    ::fixy::check::expect_dies(
        test, [&witnessed, &presented] noexcept { static_cast<void>(deref(witnessed, presented)); }, kStale);
    std::move(head).detach(s::detach_reason::InfiniteLoopProtocol{});
    CRUCIBLE_TEST_ASSERT(test, in_the_middle == minted);
    CRUCIBLE_TEST_ASSERT(test, after_one == minted + 1);
    CRUCIBLE_TEST_ASSERT(test, after_two == minted + 2);
}

// A move is not a step, so the witness reads against the handle that the
// move filled.
void test_a_witness_follows_a_move_of_the_handle(::fixy::TestRunnerCtx const& test) {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Sending>(ctx, Wire{});
    auto witnessed = ::fixy::session::mint_witnessed_at(head, protocol_storage.view());
    auto moved = std::move(head);

    CRUCIBLE_TEST_ASSERT(test, deref(witnessed, moved).size() == 3);

    static_cast<void>(std::move(moved).send(Ping{4}, send_ping).close());
}

// A session that ends releases its record, and the next session of the
// same type can claim the same record.  The claim gives the record a new
// generation, so the witness of the first session refuses the second.
void test_a_witness_refuses_a_later_session_on_the_same_record(::fixy::TestRunnerCtx const& test) {
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto first = s::mint_session<Sending>(ctx, Wire{});
    const s::watch::endpoint_id record = first.watch_endpoint();
    auto witnessed = ::fixy::session::mint_witnessed_at(first, protocol_storage.view());
    static_cast<void>(std::move(first).send(Ping{5}, send_ping).close());

    auto second = s::mint_session<Sending>(ctx, Wire{});
    CRUCIBLE_TEST_ASSERT(test, s::watch::record_index(second.watch_endpoint()) == s::watch::record_index(record));
    CRUCIBLE_TEST_ASSERT(test, !(second.watch_endpoint() == record));
    auto const& presented = second;
    ::fixy::check::expect_dies(
        test, [&witnessed, &presented] noexcept { static_cast<void>(deref(witnessed, presented)); }, kStale);

    static_cast<void>(std::move(second).send(Ping{6}, send_ping).close());
}

// ── One gate, two kinds ──────────────────────────────────────────────

void test_a_witness_of_one_kind_is_not_the_other() {
    using RowWitnessed = ::fixy::session::Witnessed<StorageView, ::fixy::session::witness::UnderRow<Cache>>;
    using AtSend = s::SessionHandle<Sending, Wire>;
    using PositionWitnessed = ::fixy::session::Witnessed<StorageView, ::fixy::session::witness::AtProtocol<AtSend>>;

    static_assert(CanDeref<RowWitnessed, FgCtx>);
    static_assert(!CanDeref<RowWitnessed, AtSend>, "a handle does not stand in for a row");
    static_assert(CanDeref<PositionWitnessed, AtSend>);
    static_assert(!CanDeref<PositionWitnessed, FgCtx>, "a context does not stand in for a protocol position");

    // Neither carrier has an accessor of its own, so a read that skipped
    // the gate has nothing to call.
    static_assert(!HasBareAccessor<RowWitnessed>);
    static_assert(!HasBareAccessor<PositionWitnessed>);
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_a_row_witnessed_borrow_reads_under_a_context_that_admits_it(test);
    pass(test, "  test_a_row_witnessed_borrow_reads_under_a_context_that_admits_it: PASSED\n");
    test_a_context_that_refuses_the_row_refuses_the_read();
    pass(test, "  test_a_context_that_refuses_the_row_refuses_the_read: PASSED\n");
    test_a_protocol_witnessed_borrow_reads_while_the_session_is_there(test);
    pass(test, "  test_a_protocol_witnessed_borrow_reads_while_the_session_is_there: PASSED\n");
    test_the_position_is_the_witness_and_not_the_spelling();
    pass(test, "  test_the_position_is_the_witness_and_not_the_spelling: PASSED\n");
    test_a_witness_refuses_another_session_of_the_same_type(test);
    pass(test, "  test_a_witness_refuses_another_session_of_the_same_type: PASSED\n");
    test_a_witness_refuses_the_same_session_after_a_loop_iteration(test);
    pass(test, "  test_a_witness_refuses_the_same_session_after_a_loop_iteration: PASSED\n");
    test_the_count_adds_one_for_each_iteration(test);
    pass(test, "  test_the_count_adds_one_for_each_iteration: PASSED\n");
    test_a_witness_follows_a_move_of_the_handle(test);
    pass(test, "  test_a_witness_follows_a_move_of_the_handle: PASSED\n");
    test_a_witness_refuses_a_later_session_on_the_same_record(test);
    pass(test, "  test_a_witness_refuses_a_later_session_on_the_same_record: PASSED\n");
    test_a_witness_of_one_kind_is_not_the_other();
    pass(test, "  test_a_witness_of_one_kind_is_not_the_other: PASSED\n");
    pass(test, "test_witnessed: PASSED\n");
    return 0;
}
