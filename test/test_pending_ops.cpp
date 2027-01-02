// Tests of PendingOps of crucible/BackgroundThread.h.  A push makes at most one
// chunk in each queue, the cut of an iteration at most one more, and no op moves.
// The gather of a cut gives its ops in order, each with its own tail, for each place
// of the first op and of the cut inside a chunk, and it leaves no chunk.
//
// The ops follow from their labels: a stream tells which labels have a tail, and the
// tail of a label has its own count of scalars and its own values.  So a tail that is
// lost, that comes two times or that goes to a different op gives a wrong read.

#include <crucible/BackgroundThread.h>
#include <crucible/ScalarTail.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

using crucible::PendingOps;
using crucible::ScalarTail;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The rows of a chunk of each queue of PendingOps.
constexpr std::uint64_t kChunkRows = 256;

// The labels that have a tail: the labels past from with a multiple of step after
// it, or no label for a step of zero.
struct Stream final {
    std::uint64_t step = 0;
    std::uint64_t from = 0;

    [[nodiscard]] constexpr bool has_tail_at(std::uint64_t label) const noexcept {
        return step != 0 && label >= from && (label - from) % step == 0;
    }
};

// A tail at each op, at each third op, at one op of 300, so whole chunks of ops
// have no tail, only after the first 400 ops, and at no op.
constexpr ::fixy::FixedArray<Stream, 5> kStreams{Stream{.step = 1}, Stream{.step = 3}, Stream{.step = 300, .from = 7},
                                                 Stream{.step = 2, .from = 400}, Stream{}};

// The count of the scalars of the tail of a label, 1 to kScalarTailCapacity.
[[nodiscard]] constexpr std::uint64_t scalars_at(std::uint64_t label) noexcept {
    return 1 + label * 7 % crucible::kScalarTailCapacity;
}

// The tail of a label.  Each scalar has a value, a position, a tag and a role that
// follow from the label and from its place.
[[nodiscard]] ScalarTail tail_at(std::uint64_t label) noexcept {
    ScalarTail tail{};
    for (std::uint64_t at = 0; at < scalars_at(label); ++at) {
        crucible::ScalarTailSlot const slot{
            .value = ::fixy::bit_cast<std::int64_t>(~(label * 100 + at)),
            .position = ::fixy::wrapping_narrow<std::uint8_t>(label + 3 * at),
            .tag = at % 2 == 0 ? crucible::ScalarType2::FLOAT : crucible::ScalarType2::INT,
            .role = label % 2 == 0 ? crucible::TailRole::DATA : crucible::TailRole::STRUCTURAL};
        CRUCIBLE_TEST_ASSERT(kTest, tail.try_append_slot(slot));
    }
    return tail;
}

// The tails of the labels from first up to end, and their scalars.
struct TailCounts final {
    std::uint64_t tails = 0;
    std::uint64_t scalars = 0;

    constexpr bool operator==(TailCounts const&) const noexcept = default;
};
[[nodiscard]] TailCounts count_tails(Stream stream, std::uint64_t first, std::uint64_t end) noexcept {
    TailCounts counts{};
    for (std::uint64_t label = first; label < end; ++label) {
        if (!stream.has_tail_at(label)) continue;
        ++counts.tails;
        counts.scalars += scalars_at(label);
    }
    return counts;
}
[[nodiscard]] TailCounts counts_of(PendingOps const& ops) noexcept {
    return TailCounts{.tails = ops.tail_count(), .scalars = ops.scalar_count()};
}

// The records of the op of a label.  The entry of each fifth op names none.
[[nodiscard]] constexpr crucible::HeldRecords records_at(std::uint64_t label) noexcept {
    crucible::MetaIndex const start{5 * label + 1};
    return label % 5 == 0 ? crucible::HeldRecords::unnamed_at(start) : crucible::HeldRecords::named_at(start);
}

void push_op(PendingOps& ops, Stream stream, std::uint64_t label) {
    crucible::TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{label + 1};
    crucible::ScopeHash const scope{label + 2};
    crucible::CallsiteHash const callsite{label + 3};
    crucible::OpDepth const depth{::fixy::wrapping_narrow<std::uint16_t>(label % 7)};
    bool const is_pushed =
        stream.has_tail_at(label)
            ? ops.try_push_tailed(kAlloc, entry, records_at(label), scope, callsite, depth, tail_at(label)).is_ok()
            : ops.try_push(kAlloc, entry, records_at(label), scope, callsite, depth).is_ok();
    CRUCIBLE_TEST_ASSERT(kTest, is_pushed && "the host has memory for the held ops");
}

// The count oldest ops with their tails, which leave the held ones.
[[nodiscard]] PendingOps cut_oldest(PendingOps& ops, std::uint64_t count) {
    return PendingOps::try_take_front_blocks(ops, kAlloc, count).expect("the host has memory for a cut").cut();
}

[[nodiscard]] crucible::GatheredOps gather(PendingOps& ops) {
    return ops.try_gather(kAlloc).expect("the heap gives each column");
}

// True when the gathered ops are the ops of the labels from first, each with its own
// tail, and no other tail is there.  Complexity: O(the ops and their scalars).
[[nodiscard]] bool holds_labels_from(crucible::GatheredOps const& gathered, Stream stream, std::uint64_t first) {
    ::fixy::View<ScalarTail const> const tails = gathered.tails.view().column(::fixy::index<0>());
    return ::fixy::with_rows(gathered.ops.view(), [tails, stream, first](auto rows) noexcept {
        bool is_each_right = true;
        std::uint32_t tails_before = 0;
        for (auto const row : rows.rows()) {
            std::uint64_t const label = first + row.raw();
            is_each_right &= rows.at(::fixy::index<0>(), row).schema_hash.raw() == label + 1;
            is_each_right &= rows.at(::fixy::index<1>(), row) == records_at(label).meta_start();
            is_each_right &= rows.at(::fixy::index<2>(), row).raw() == label + 2;
            is_each_right &= rows.at(::fixy::index<3>(), row).raw() == label + 3;
            is_each_right &= rows.at(::fixy::index<4>(), row).raw() == label % 7;
            crucible::OpTail const tail = rows.at(::fixy::index<5>(), row);
            is_each_right &= tail.has_tail() == stream.has_tail_at(label);
            for (std::uint32_t const index : tail.index()) {
                is_each_right &= index == tails_before;
                is_each_right &= tails.get(index).is_some_and(
                    [label](auto const& held) noexcept { return *held == tail_at(label); });
                ++tails_before;
            }
        }
        return is_each_right && tails.size() == tails_before;
    });
}

// Holds the ops from dropped to count, cuts taken of them, and reads both sides.
void check_a_cut(Stream stream, std::uint64_t dropped, std::uint64_t taken, std::uint64_t kept) {
    PendingOps ops{};
    std::uint64_t const count = dropped + taken + kept;
    for (std::uint64_t label = 0; label < count; ++label) {
        std::uint64_t const chunks = ops.chunk_count();
        push_op(ops, stream, label);
        // An op with no tail touches only the queue of the ops.
        CRUCIBLE_TEST_ASSERT(kTest, ops.chunk_count() <= chunks + (stream.has_tail_at(label) ? 3 : 1));
    }
    CRUCIBLE_TEST_ASSERT(kTest, counts_of(ops) == count_tails(stream, 0, count));
    ops.drop_oldest(dropped);
    CRUCIBLE_TEST_ASSERT(kTest, counts_of(ops) == count_tails(stream, dropped, count));

    std::uint64_t const chunks = ops.chunk_count();
    std::uint64_t const edge = dropped + taken;
    crucible::BgBuildWork work{.floor_behind = records_at(edge).record_start(), .ops = cut_oldest(ops, taken)};
    PendingOps& cut = work.ops;
    CRUCIBLE_TEST_ASSERT(kTest, cut.size() == taken && ops.size() == kept);
    CRUCIBLE_TEST_ASSERT(kTest, counts_of(cut) == count_tails(stream, dropped, edge));
    CRUCIBLE_TEST_ASSERT(kTest, counts_of(ops) == count_tails(stream, edge, count));
    // A cut that takes no tail divides a chunk of the ops alone.
    CRUCIBLE_TEST_ASSERT(kTest, cut.chunk_count() + ops.chunk_count() <= chunks + (cut.tail_count() == 0 ? 1 : 3));
    if (kept != 0) CRUCIBLE_TEST_ASSERT(kTest, ops.record_start(0) == records_at(edge).record_start());
    if (taken != 0) CRUCIBLE_TEST_ASSERT(kTest, cut.record_start(taken - 1) == records_at(edge - 1).record_start());

    // The records of a work go up to the floor behind it, so they hold those of its newest op.
    CRUCIBLE_TEST_ASSERT(
        kTest, work.record_count() == records_at(edge).record_start().raw() - records_at(dropped).record_start().raw());

    crucible::GatheredOps const gathered = gather(work.ops);
    CRUCIBLE_TEST_ASSERT(kTest, work.ops.size() == 0 && work.ops.chunk_count() == 0 && work.record_count() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, gathered.ops.size() == taken && holds_labels_from(gathered, stream, dropped));

    // The kept ops go on with the next pushes, as the next iteration does.
    push_op(ops, stream, count);
    crucible::GatheredOps const rest = gather(ops);
    CRUCIBLE_TEST_ASSERT(kTest, rest.ops.size() == kept + 1 && holds_labels_from(rest, stream, edge));
}

void test_a_cut_gathers_its_ops_in_order() {
    // The cases that put an edge of the scalars inside a chunk, and the cases whose cut
    // has a tail with scalars in two chunks.
    std::uint64_t edges_inside = 0;
    std::uint64_t divided_tails = 0;
    for (Stream const stream : kStreams) {
        for (std::uint64_t const dropped : ::fixy::FixedArray<std::uint64_t, 5>{0, 1, 100, 256, 700}) {
            for (std::uint64_t const taken :
                 ::fixy::FixedArray<std::uint64_t, 8>{0, 1, 155, 156, 256, 257, 512, 3000}) {
                for (std::uint64_t const kept : ::fixy::FixedArray<std::uint64_t, 4>{0, 1, 5, 300})
                    check_a_cut(stream, dropped, taken, kept);
                std::uint64_t scalar = count_tails(stream, 0, dropped).scalars;
                for (std::uint64_t label = dropped; label < dropped + taken; ++label) {
                    if (!stream.has_tail_at(label)) continue;
                    std::uint64_t const last = scalar + scalars_at(label) - 1;
                    if (scalar / kChunkRows != last / kChunkRows) ++divided_tails;
                    scalar = last + 1;
                }
                if (scalar % kChunkRows != 0) ++edges_inside;
            }
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, edges_inside > 50 && divided_tails > 50 && "the cases lost their hard places");
    ::fixy::check::pass(kTest, "  test_a_cut_gathers_its_ops_in_order: PASSED\n");
}

// The detect stage drops one op for each op that it adds.  Each drop takes the tail of
// its op away and no other one, and the chunks of each queue go with their rows.
void test_a_drop_takes_the_tails_of_its_ops() {
    constexpr std::uint64_t kWindow = 300;
    constexpr std::uint64_t kLabels = 3000;
    for (Stream const stream : kStreams) {
        PendingOps ops{};
        TailCounts expected{};
        for (std::uint64_t label = 0; label < kLabels; ++label) {
            push_op(ops, stream, label);
            TailCounts const added = count_tails(stream, label, label + 1);
            expected = {.tails = expected.tails + added.tails, .scalars = expected.scalars + added.scalars};
            if (label >= kWindow) {
                ops.drop_oldest(1);
                TailCounts const dropped = count_tails(stream, label - kWindow, label - kWindow + 1);
                expected = {.tails = expected.tails - dropped.tails, .scalars = expected.scalars - dropped.scalars};
            }
            CRUCIBLE_TEST_ASSERT(kTest, counts_of(ops) == expected);
            // The rows of n lie in at most n / kChunkRows + 2 chunks.
            CRUCIBLE_TEST_ASSERT(kTest, ops.chunk_count()
                                            <= (ops.size() + expected.tails + expected.scalars) / kChunkRows + 6);
        }
        crucible::GatheredOps const gathered = gather(ops);
        CRUCIBLE_TEST_ASSERT(kTest, gathered.ops.size() == kWindow);
        CRUCIBLE_TEST_ASSERT(kTest, holds_labels_from(gathered, stream, kLabels - kWindow));
    }
    ::fixy::check::pass(kTest, "  test_a_drop_takes_the_tails_of_its_ops: PASSED\n");
}

// A tail can have no scalar: the record path takes such a tail, and the op then has a
// tail of no scalar.  Here each tail of a cut is empty, and the scalars of earlier ops
// moved the queue of the scalars past its start.  The counts pass one run of the gather.
void test_a_cut_can_hold_only_empty_tails() {
    constexpr std::uint64_t kEarlier = 300;
    constexpr Stream kEach{.step = 1};
    for (std::uint64_t const empties : ::fixy::FixedArray<std::uint64_t, 6>{1, 3, 256, 257, 600, 1500}) {
        for (std::uint64_t const dropped : ::fixy::FixedArray<std::uint64_t, 4>{0, 1, 256, 300}) {
            if (dropped > empties) continue;
            PendingOps ops{};
            for (std::uint64_t label = 0; label < kEarlier; ++label)
                push_op(ops, kEach, label);
            ops.drop_oldest(kEarlier);
            for (std::uint64_t op = 0; op < empties; ++op)
                CRUCIBLE_TEST_ASSERT(
                    kTest, ops.try_push_tailed(kAlloc, {}, crucible::HeldRecords{}, {}, {}, {}, ScalarTail{}).is_ok());
            for (std::uint64_t label = kEarlier; label < 2 * kEarlier; ++label)
                push_op(ops, kEach, label);

            PendingOps cut = cut_oldest(ops, empties);
            cut.drop_oldest(dropped);
            std::uint64_t const left = empties - dropped;
            CRUCIBLE_TEST_ASSERT(kTest, counts_of(cut) == (TailCounts{.tails = left, .scalars = 0}));
            crucible::GatheredOps const gathered = gather(cut);
            CRUCIBLE_TEST_ASSERT(kTest, gathered.ops.size() == left && gathered.tails.size() == left);
            for (ScalarTail const& tail : gathered.tails.view().column(::fixy::index<0>()))
                CRUCIBLE_TEST_ASSERT(kTest, tail == ScalarTail{});
            CRUCIBLE_TEST_ASSERT(kTest, holds_labels_from(gather(ops), kEach, kEarlier));
        }
    }
    ::fixy::check::pass(kTest, "  test_a_cut_can_hold_only_empty_tails: PASSED\n");
}

// The empty ops hold no chunk, a drop past the size drops each op, and a clear gives
// each chunk back.  Ops with no tail take no chunk for tails.
void test_empty_ops_hold_no_chunk() {
    for (Stream const stream : kStreams) {
        PendingOps ops{};
        CRUCIBLE_TEST_ASSERT(kTest, ops.size() == 0 && ops.chunk_count() == 0);
        crucible::GatheredOps const none = gather(ops);
        CRUCIBLE_TEST_ASSERT(kTest, none.ops.size() == 0 && none.tails.size() == 0);
        for (std::uint64_t label = 0; label < 1000; ++label)
            push_op(ops, stream, label);
        if (stream.step == 0) CRUCIBLE_TEST_ASSERT(kTest, ops.chunk_count() == 4);
        ops.drop_oldest(2000);
        CRUCIBLE_TEST_ASSERT(kTest, ops.size() == 0 && counts_of(ops) == TailCounts{});
        push_op(ops, stream, 9);
        CRUCIBLE_TEST_ASSERT(kTest, ops.size() == 1 && ops.record_start(0) == records_at(9).record_start());
        CRUCIBLE_TEST_ASSERT(kTest, counts_of(ops) == count_tails(stream, 9, 10));
        ops.clear();
        CRUCIBLE_TEST_ASSERT(kTest, ops.size() == 0 && ops.chunk_count() == 0);
        for (std::uint64_t label = 20; label < 900; ++label)
            push_op(ops, stream, label);
        CRUCIBLE_TEST_ASSERT(kTest, holds_labels_from(gather(ops), stream, 20));
    }
    ::fixy::check::pass(kTest, "  test_empty_ops_hold_no_chunk: PASSED\n");
}

// A read of an op that the object does not hold ends the process, and so does a
// position of the log whose top bit the word of the records cannot hold.
void test_a_wrong_position_ends_the_process() {
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            PendingOps const fresh{};
            static_cast<void>(fresh.record_start(0));
        },
        "holds(position)");
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            static_cast<void>(crucible::HeldRecords::named_at(crucible::MetaIndex{(std::uint64_t{1} << 63) + 5}));
        },
        "position.raw() >> 63 == 0");
    ::fixy::check::pass(kTest, "  test_a_wrong_position_ends_the_process: PASSED\n");
}

}  // namespace

int main() {
    test_a_cut_gathers_its_ops_in_order();
    test_a_drop_takes_the_tails_of_its_ops();
    test_a_cut_can_hold_only_empty_tails();
    test_empty_ops_hold_no_chunk();
    test_a_wrong_position_ends_the_process();
    ::fixy::check::pass(kTest, "test_pending_ops: 5 groups, all passed\n");
    return 0;
}
