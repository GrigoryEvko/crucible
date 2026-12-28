// Tests of PendingOps of crucible/BackgroundThread.h.  A push makes at most one
// chunk, the cut of an iteration at most one more, and no op moves.  The columns
// of a gather hold the ops of the cut in order, for each place of the first op
// and of the cut inside a chunk, and the gather leaves no chunk.

#include <crucible/BackgroundThread.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

using crucible::PendingOps;
using crucible::TailRecord;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// Each third op has a tail, so the op of a label has the tails of the labels
// before it before its own.
[[nodiscard]] constexpr bool has_tail_at(std::uint64_t label) noexcept { return label % 3 == 0; }
[[nodiscard]] constexpr std::uint64_t tails_before(std::uint64_t label) noexcept { return (label + 2) / 3; }

// Pushes the op of a label.  Each part of the op follows from its label, so a read
// names the op that it reads.
void push_op(PendingOps& ops, std::uint64_t label) {
    crucible::TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{label + 1};
    crucible::HeldRecordPositions const positions{
        .meta_start = crucible::MetaIndex{5 * label},
        .record_start = crucible::MetaIndex{5 * label + 1},
        .tail = crucible::HeldTail{.start = TailRecord{tails_before(label)}, .has_tail = has_tail_at(label)}};
    ops.push(kAlloc, entry, positions, crucible::ScopeHash{label + 2}, crucible::CallsiteHash{label + 3},
             crucible::OpDepth{::fixy::wrapping_narrow<std::uint16_t>(label % 7)});
}

// True when the columns hold the ops of the labels from first, and each tail
// counts from first_tail.  Complexity: O(the ops).
[[nodiscard]] bool holds_labels_from(crucible::TraceOpColumns const& columns, std::uint64_t first,
                                     std::uint64_t first_tail) noexcept {
    return ::fixy::with_rows(columns.view(), [first, first_tail](auto rows) noexcept {
        bool is_each_right = true;
        for (auto const row : rows.rows()) {
            std::uint64_t const label = first + row.raw();
            is_each_right &= rows.at(::fixy::index<0>(), row).schema_hash.raw() == label + 1;
            is_each_right &= rows.at(::fixy::index<1>(), row).raw() == 5 * label;
            is_each_right &= rows.at(::fixy::index<2>(), row).raw() == label + 2;
            is_each_right &= rows.at(::fixy::index<3>(), row).raw() == label + 3;
            is_each_right &= rows.at(::fixy::index<4>(), row).raw() == label % 7;
            crucible::OpTail const tail = rows.at(::fixy::index<5>(), row);
            is_each_right &= tail.has_tail() == has_tail_at(label);
            is_each_right &= tail.index().value_or(0) == (has_tail_at(label) ? tails_before(label) - first_tail : 0);
        }
        return is_each_right;
    });
}

// Holds the ops from dropped to count, cuts taken of them, and reads both sides.
void check_a_cut(std::uint64_t dropped, std::uint64_t taken, std::uint64_t kept) {
    PendingOps ops{};
    std::uint64_t const count = dropped + taken + kept;
    for (std::uint64_t label = 0; label < count; ++label) {
        std::uint64_t const chunks = ops.chunk_count();
        push_op(ops, label);
        CRUCIBLE_TEST_ASSERT(kTest, ops.chunk_count() <= chunks + 1);
    }
    ops.drop_oldest(dropped);
    std::uint64_t const chunks = ops.chunk_count();
    PendingOps cut = ops.take_oldest(kAlloc, taken);
    CRUCIBLE_TEST_ASSERT(kTest, cut.size() == taken && ops.size() == kept);
    CRUCIBLE_TEST_ASSERT(kTest, cut.chunk_count() + ops.chunk_count() <= chunks + 1);
    if (kept != 0) CRUCIBLE_TEST_ASSERT(kTest, ops.record_start(0).raw() == 5 * (dropped + taken) + 1);
    if (taken != 0) CRUCIBLE_TEST_ASSERT(kTest, cut.record_start(taken - 1).raw() == 5 * (dropped + taken - 1) + 1);

    std::uint64_t const first_tail = tails_before(dropped);
    crucible::TraceOpColumns const columns = cut.gather(kAlloc, TailRecord{first_tail});
    CRUCIBLE_TEST_ASSERT(kTest, cut.size() == 0 && cut.chunk_count() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, columns.size() == taken && holds_labels_from(columns, dropped, first_tail));

    // The kept ops go on with the next pushes, as the next iteration does.
    push_op(ops, count);
    crucible::TraceOpColumns const rest = ops.gather(kAlloc, TailRecord{tails_before(dropped + taken)});
    CRUCIBLE_TEST_ASSERT(kTest, rest.size() == kept + 1);
    CRUCIBLE_TEST_ASSERT(kTest, holds_labels_from(rest, dropped + taken, tails_before(dropped + taken)));
}

void test_a_cut_gathers_its_ops_in_order() {
    for (std::uint64_t const dropped : ::fixy::FixedArray<std::uint64_t, 5>{0, 1, 100, 256, 700}) {
        for (std::uint64_t const taken : ::fixy::FixedArray<std::uint64_t, 8>{0, 1, 155, 156, 256, 257, 512, 3000}) {
            for (std::uint64_t const kept : ::fixy::FixedArray<std::uint64_t, 4>{0, 1, 5, 300})
                check_a_cut(dropped, taken, kept);
        }
    }
    ::fixy::check::pass(kTest, "  test_a_cut_gathers_its_ops_in_order: PASSED\n");
}

// The empty ops hold no chunk, a drop past the size drops each op, and a clear
// gives each chunk back.
void test_empty_ops_hold_no_chunk() {
    PendingOps ops{};
    CRUCIBLE_TEST_ASSERT(kTest, ops.size() == 0 && ops.chunk_count() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, ops.gather(kAlloc, TailRecord{0}).size() == 0);
    for (std::uint64_t label = 0; label < 1000; ++label)
        push_op(ops, label);
    ops.drop_oldest(2000);
    CRUCIBLE_TEST_ASSERT(kTest, ops.size() == 0);
    push_op(ops, 9);
    CRUCIBLE_TEST_ASSERT(kTest, ops.size() == 1 && ops.record_start(0).raw() == 46);
    CRUCIBLE_TEST_ASSERT(kTest, ops.tail(0).has_tail && ops.tail(0).start == TailRecord{tails_before(9)});
    ops.clear();
    CRUCIBLE_TEST_ASSERT(kTest, ops.size() == 0 && ops.chunk_count() == 0);
    ::fixy::check::pass(kTest, "  test_empty_ops_hold_no_chunk: PASSED\n");
}

// A read of an op that the object does not hold ends the process.
void test_a_read_past_the_ops_ends_the_process() {
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            PendingOps const fresh{};
            static_cast<void>(fresh.record_start(0));
        },
        "holds(position)");
    ::fixy::check::pass(kTest, "  test_a_read_past_the_ops_ends_the_process: PASSED\n");
}

}  // namespace

int main() {
    test_a_cut_gathers_its_ops_in_order();
    test_empty_ops_hold_no_chunk();
    test_a_read_past_the_ops_ends_the_process();
    ::fixy::check::pass(kTest, "test_pending_ops: 3 groups, all passed\n");
    return 0;
}
