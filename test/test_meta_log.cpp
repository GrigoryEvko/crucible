#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <fixy/Aliases.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include "filtered_call.h"
#include "foundation/limited_child.h"
#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using namespace crucible;

static void test_empty_state() {
    crucible::test::OpenLog log{};
    CRUCIBLE_TEST_ASSERT(kTest, log.size().peek() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, !log.try_append(mint_checked_meta_run(::fixy::View<const TensorMeta>{})).is_valid());
    ::fixy::check::pass(kTest, "  test_empty:                     PASSED\n");
}

// The buffers of a host that takes no policy of their memory.  The ring takes an op, and the log takes
// one lap of records and holds each one.  Its first segments have pages, and the producer takes the
// others without.
static void require_records_with_no_policy() {
    crucible::test::OpenLog log{MetaIndex{0}, ::fixy::ByteCount{0}};
    crucible::test::OpenRing ring{};
    CRUCIBLE_TEST_ASSERT(kTest, log.ready_segments() == MetaLog::START_READY);
    TraceRing::Entry entry{};
    entry.schema_hash = SchemaHash{0x5000};
    entry.shape_hash = ShapeHash{0x9000};
    CRUCIBLE_TEST_ASSERT(kTest, ring.try_append(entry) && ring.total_produced() == 1);

    const auto record_at = [](uint64_t position) noexcept {
        return crucible::test::synthetic_meta(SyntheticAddress{(position + 1) * 64});
    };
    for (uint64_t position = 0; position < log.capacity(); ++position) {
        const ::fixy::FixedArray<TensorMeta, 1> record{record_at(position)};
        CRUCIBLE_TEST_ASSERT(kTest, log.try_append(mint_meta_run(record.view())) == MetaIndex{position});
    }
    for (uint64_t position = 0; position < log.capacity(); position += 61)
        CRUCIBLE_TEST_ASSERT(kTest, log.copy_record(MetaIndex{position}) == record_at(position));
}

// A host can refuse the policy call, such as a container with a filter of its system calls.
static void test_a_refused_policy_changes_no_record() {
    constexpr uint8_t kNoFilter = 7;
    namespace fp = ::fixy::process;
    const auto run_with_no_policy_call = []() noexcept {
        const bool is_filtered = crucible::test::filter_call({.call = crucible::test::FilteredSyscall::mbind,
                                                              .mask = 0,
                                                              .error = ::fixy::some(::foundation::os::Errno::eperm)});
        if (!is_filtered) fp::exit_now(kTest, kNoFilter);
        require_records_with_no_policy();
    };
    fp::Child child = fp::spawn_child(kTest, run_with_no_policy_call).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a filter of the system calls of a child\n");
        return;
    }
    crucible::test::require_clean_exit(kTest, report);
    ::fixy::check::pass(kTest, "  test_a_refused_policy:          PASSED\n");
}

static void test_single_append_returns_index_zero() {
    crucible::test::OpenLog log{};
    TensorMeta m = crucible::test::synthetic_meta(SyntheticAddress{0x1000});
    const ::fixy::FixedArray<TensorMeta, 1> record{m};
    auto idx = log.try_append(mint_meta_run(record.view()));
    CRUCIBLE_TEST_ASSERT(kTest, idx.is_valid());
    CRUCIBLE_TEST_ASSERT(kTest, idx.raw() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, log.size().peek() == 1);
    const TensorMeta got = log.copy_record(idx);
    CRUCIBLE_TEST_ASSERT(kTest, got.data_ptr == m.data_ptr);
    CRUCIBLE_TEST_ASSERT(kTest, ::crucible::raw_tensor_dim(got.sizes[0]) == 128);
    CRUCIBLE_TEST_ASSERT(kTest, ::crucible::raw_tensor_dim(got.sizes[1]) == 256);
    // A copy of a record and the record of the caller lie outside the buffer.
    CRUCIBLE_TEST_ASSERT(kTest, !log.holds_record(got) && !log.holds_record(m));
    ::fixy::check::pass(kTest, "  test_single_append:             PASSED\n");
}

static void test_batch_append_and_monotonic() {
    crucible::test::OpenLog log{};
    ::fixy::FixedArray<TensorMeta, 8> batch{};
    for (const auto index : batch.indices()) {
        const TensorMeta meta = crucible::test::synthetic_meta(SyntheticAddress{0x1000 + index.raw() * 16});
        batch.set(index, meta);
    }
    const ::fixy::View<const TensorMeta> records{batch.view()};
    auto idx1 = log.try_append(mint_checked_meta_run(records.window(0, 3).expect("the first run fits the batch")));
    auto idx2 = log.try_append(mint_checked_meta_run(records.window(3, 5).expect("the second run fits the batch")));
    CRUCIBLE_TEST_ASSERT(kTest, idx1.is_valid() && idx2.is_valid());
    CRUCIBLE_TEST_ASSERT(kTest, idx1.raw() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, idx2.raw() == 3);
    CRUCIBLE_TEST_ASSERT(kTest, log.size().peek() == 8);

    // The copy of the two appends is the eight records in their order.
    auto const& log_read = log;
    ::fixy::FixedArray<TensorMeta, 8> const copied = ::fixy::build_fixed_array<TensorMeta, 8>(
        [&log_read, idx1](auto run) noexcept { log_read.copy_run(idx1, std::move(run)); });
    for (size_t i = 0; i < 8; ++i) {
        CRUCIBLE_TEST_ASSERT(
            kTest, copied.get(i).expect("a test reads an element at or past the count of its array")->data_ptr
                       == batch.get(i).expect("a test reads an element at or past the count of its array")->data_ptr);
    }
    ::fixy::check::pass(kTest, "  test_batch_monotonic:           PASSED\n");
}

static void test_tail_advance_frees_capacity() {
    crucible::test::OpenLog log{};
    TensorMeta m = crucible::test::synthetic_meta(SyntheticAddress{0x2000});
    const ::fixy::FixedArray<TensorMeta, 1> record{m};
    auto idx = log.try_append(mint_meta_run(record.view()));
    CRUCIBLE_TEST_ASSERT(kTest, log.size().peek() == 1);
    log.release_to(::crucible::MetaIndex{idx.raw() + 1});
    CRUCIBLE_TEST_ASSERT(kTest, log.size().peek() == 0);
    // Freeing capacity does not rewind the index.  Indices keep
    // counting, so the next append is 1 and not 0.
    auto idx2 = log.try_append(mint_meta_run(record.view()));
    CRUCIBLE_TEST_ASSERT(kTest, idx2.raw() == 1);
    ::fixy::check::pass(kTest, "  test_tail_advance:              PASSED\n");
}

static void test_reset_zeroes_both_pointers() {
    crucible::test::OpenLog log{};
    TensorMeta m = crucible::test::synthetic_meta(SyntheticAddress{0x3000});
    const ::fixy::FixedArray<TensorMeta, 1> record{m};
    for (int i = 0; i < 10; ++i)
        (void)log.try_append(mint_meta_run(record.view()));
    log.release_to(::crucible::MetaIndex{5});
    log.reset();
    CRUCIBLE_TEST_ASSERT(kTest, log.size().peek() == 0);
    // A reset does rewind the index, where advancing the tail does not.
    auto idx = log.try_append(mint_meta_run(record.view()));
    CRUCIBLE_TEST_ASSERT(kTest, idx.raw() == 0);
    // The reset rewinds the copy of the tail of the consumer end too, so a
    // release after it moves the tail from zero.
    log.release_to(::crucible::MetaIndex{1});
    CRUCIBLE_TEST_ASSERT(kTest, log.total_released() == ::crucible::MetaIndex{1} && log.size().peek() == 0);
    ::fixy::check::pass(kTest, "  test_reset:                     PASSED\n");
}

static void test_copy_run_across_the_end() {
    // The counters start three slots from the end of the ring.  The
    // next append then passes the end.  A fill and a drain of the ring hold a
    // second buffer of 176 MB, and the ring holds 176 MB too.
    const uint32_t near_end = MetaLog::DEFAULT_CAPACITY - 3;
    crucible::test::OpenLog log{MetaIndex{near_end}};
    CRUCIBLE_TEST_ASSERT(kTest, log.size().peek() == 0);

    // Five entries into three remaining slots: the batch straddles the
    // end of the ring.
    ::fixy::FixedArray<TensorMeta, 5> tail5{};
    for (const auto index : tail5.indices()) {
        const TensorMeta meta = crucible::test::synthetic_meta(SyntheticAddress{0x5000 + index.raw() * 0x100});
        tail5.set(index, meta);
    }
    auto idx = log.try_append(mint_meta_run(tail5.view()));
    CRUCIBLE_TEST_ASSERT(kTest, idx.is_valid());
    CRUCIBLE_TEST_ASSERT(kTest, idx.raw() == near_end);

    // The copy joins the three records at the end of the buffer and the two
    // at its start, in the order of the append.
    auto const& log_read = log;
    ::fixy::FixedArray<TensorMeta, 5> const copied = ::fixy::build_fixed_array<TensorMeta, 5>(
        [&log_read, idx](auto run) noexcept { log_read.copy_run(idx, std::move(run)); });
    for (uint32_t i = 0; i < 5; ++i) {
        CRUCIBLE_TEST_ASSERT(
            kTest, copied.get(i).expect("a test reads an element at or past the count of its array")->data_ptr
                       == tail5.get(i).expect("a test reads an element at or past the count of its array")->data_ptr);
    }

    // The copy through the write lease of a run of an arena gives the same
    // records in the same order, with one write of each element.
    ::fixy::with_bump_arena(
        kTest.cap().alloc, ::fixy::ArenaBlockSize{::fixy::Quantity<::fixy::unit::Byte, size_t>{4096}},
        [&log_read, idx, &tail5](auto& arena) noexcept {
            const auto written = log_read.copy_run_written(arena, idx, 5, [](MetaIndex /*copied*/) noexcept {});
            uint32_t position = 0;
            for (const TensorMeta& record : written.view()) {
                CRUCIBLE_TEST_ASSERT(kTest, record == *tail5.get(position).expect("the run holds five records"));
                ++position;
            }
            CRUCIBLE_TEST_ASSERT(kTest, position == 5);
        });

    // A run that does not pass the end is one copy.
    ::fixy::FixedArray<TensorMeta, 2> const head2 = ::fixy::build_fixed_array<TensorMeta, 2>(
        [&log_read, near_end](auto run) noexcept { log_read.copy_run(MetaIndex{near_end + 3}, std::move(run)); });
    CRUCIBLE_TEST_ASSERT(kTest, head2.at(::fixy::index<0>()).data_ptr == tail5.at(::fixy::index<3>()).data_ptr);
    CRUCIBLE_TEST_ASSERT(kTest, head2.at(::fixy::index<1>()).data_ptr == tail5.at(::fixy::index<4>()).data_ptr);
    ::fixy::check::pass(kTest, "  test_copy_run_across_the_end:   PASSED\n");
}

// The head and the tail count each record that the log held, and the index of
// a record is its count.  Appends and releases pass 2^32 records with no wrap.
// In 32 bits the record at 2^32 - 1 takes the index of none, and the append
// after it moves the head back.
static void test_counters_pass_two_to_the_32() {
    // The log starts sixteen records before the wrap of 32 bits.
    constexpr uint32_t BELOW_WRAP = 0xFFFFFFF0u;
    crucible::test::OpenLog log{MetaIndex{BELOW_WRAP}};

    ::fixy::FixedArray<TensorMeta, 32> run{};
    for (const auto index : run.indices()) {
        const TensorMeta meta = crucible::test::synthetic_meta(SyntheticAddress{0x6000 + index.raw() * 0x100});
        run.set(index, meta);
    }
    const ::fixy::View<const TensorMeta> records{run.view()};
    const MetaIndex first =
        log.try_append(mint_checked_meta_run(records.window(0, 15).expect("the first run fits the array")));
    CRUCIBLE_TEST_ASSERT(kTest, first.is_valid() && first.raw() == uint64_t{BELOW_WRAP});
    const MetaIndex last_below =
        log.try_append(mint_checked_meta_run(records.window(15, 1).expect("the record fits the array")));
    CRUCIBLE_TEST_ASSERT(kTest, last_below.is_valid() && last_below.raw() == uint64_t{BELOW_WRAP} + 15);
    const MetaIndex across =
        log.try_append(mint_checked_meta_run(records.window(16, 16).expect("the last run fits the array")));
    CRUCIBLE_TEST_ASSERT(kTest, across.is_valid() && across.raw() == (uint64_t{1} << 32));
    CRUCIBLE_TEST_ASSERT(kTest, log.size().peek() == 32);

    // The records keep their order across the boundary, in the copy of the
    // run and in the copy of one record at each index.
    auto const& log_read = log;
    ::fixy::FixedArray<TensorMeta, 32> const copied = ::fixy::build_fixed_array<TensorMeta, 32>(
        [&log_read, first](auto cells) noexcept { log_read.copy_run(first, std::move(cells)); });
    for (uint32_t i = 0; i < 32; ++i) {
        CRUCIBLE_TEST_ASSERT(
            kTest, copied.get(i).expect("a test reads an element at or past the count of its array")->data_ptr
                       == run.get(i).expect("a test reads an element at or past the count of its array")->data_ptr);
    }
    const TensorMeta read_below = log.copy_record(last_below);
    const TensorMeta read_across = log.copy_record(across);
    CRUCIBLE_TEST_ASSERT(kTest, read_below.data_ptr == run.at(::fixy::index<15>()).data_ptr);
    CRUCIBLE_TEST_ASSERT(kTest, read_across.data_ptr == run.at(::fixy::index<16>()).data_ptr);

    log.release_to(::crucible::MetaIndex{across.raw() + 16});
    CRUCIBLE_TEST_ASSERT(kTest, log.size().peek() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, log.total_released() == ::crucible::MetaIndex{(uint64_t{1} << 32) + 16});
    ::fixy::check::pass(kTest, "  test_counters_pass_2_to_the_32: PASSED\n");
}

// walk_run lends the records of a run in their order.  The run passes the end of a turn, and the
// next turn stands in the next segment, so the run is one part.  A run with no record makes no
// call, and the walk ends at the first part whose call gives false.  A run of two parts is in
// test_meta_log_provision.cpp.
static void test_walk_run_lends_the_records_in_their_order() {
    const uint32_t near_end = MetaLog::DEFAULT_CAPACITY - 3;
    crucible::test::OpenLog log{MetaIndex{near_end}};
    ::fixy::FixedArray<TensorMeta, 5> records{};
    for (const auto index : records.indices())
        records.set(index, crucible::test::synthetic_meta(SyntheticAddress{0x5000 + index.raw() * 0x100}));
    CRUCIBLE_TEST_ASSERT(kTest, log.try_append(mint_meta_run(records.view())) == MetaIndex{near_end});

    const MetaLogConsumerView view = log.view();
    // Walks the records from first to the one before end, and gives the count of the parts.
    const auto count_parts = [view, near_end, &records](uint32_t first, uint32_t end) noexcept {
        uint32_t parts = 0;
        uint32_t position = first;
        const PublishedRun run =
            mint_published_run(view, MetaIndex{near_end + first}, MetaIndex{near_end + end}).expect("the log holds it");
        const bool is_whole =
            view->walk_run(run, [&parts, &position, &records](::fixy::View<TensorMeta const> part) noexcept {
                ++parts;
                for (const TensorMeta& record : part) {
                    CRUCIBLE_TEST_ASSERT(kTest, record == *records.get(position).expect("the run holds five records"));
                    ++position;
                }
                return true;
            });
        CRUCIBLE_TEST_ASSERT(kTest, is_whole && position == end);
        return parts;
    };
    CRUCIBLE_TEST_ASSERT(kTest, count_parts(0, 5) == 1);
    CRUCIBLE_TEST_ASSERT(kTest, count_parts(0, 3) == 1);
    CRUCIBLE_TEST_ASSERT(kTest, count_parts(3, 5) == 1);
    CRUCIBLE_TEST_ASSERT(kTest, count_parts(2, 2) == 0);

    uint32_t calls = 0;
    const PublishedRun whole =
        mint_published_run(view, MetaIndex{near_end}, MetaIndex{near_end + 5}).expect("the log holds it");
    CRUCIBLE_TEST_ASSERT(kTest, !view->walk_run(whole, [&calls](::fixy::View<TensorMeta const> /*part*/) noexcept {
        ++calls;
        return false;
    }));
    CRUCIBLE_TEST_ASSERT(kTest, calls == 1);
    ::fixy::check::pass(kTest, "  test_walk_run_lends_the_records_in_their_order: PASSED\n");
}

// A run longer than the buffer holds records that the producer wrote over.
// The copy refuses such a run before it reads a slot.  The copy runs in a
// child through expect_dies of the Check family.
static void test_copy_run_refuses_a_run_longer_than_the_buffer(::fixy::TestRunnerCtx const& test) {
    crucible::test::OpenLog log{};
    const ::fixy::FixedArray<TensorMeta, 2> records{crucible::test::synthetic_meta(SyntheticAddress{0x5000}),
                                                    crucible::test::synthetic_meta(SyntheticAddress{0x6000})};
    CRUCIBLE_TEST_ASSERT(test, log.try_append(mint_meta_run(records.view())) == MetaIndex{0});
    const MetaLogConsumerView view = log.view();
    const PublishedRun run =
        mint_published_run(view, MetaIndex{0}, MetaIndex{2}).expect("the log holds the two records");
    ::fixy::HeapArray<TensorMeta> destination = ::fixy::mint_heap_array(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<TensorMeta>::constant<3>(), TensorMeta{});
    ::fixy::check::expect_dies(
        test,
        [view, run, &destination] noexcept {
            destination = ::fixy::with_mut(std::move(destination),
                                           [view, run](auto cells) noexcept { view->copy_run(run, std::move(cells)); });
        },
        ::fixy::TextView{"foundation: contract violation: dst.size() == run.count()"});
    ::fixy::check::pass(test, "  test_copy_run_refuses_long_run: PASSED\n");
}

// mint_published_run gives a run only when the producer published each of
// its records and the consumer released none.  A read of copy_record past
// the head of an empty log gave a record with no refusal, and the mint now
// refuses that run.
static void test_published_run_holds_only_live_records() {
    crucible::test::OpenLog log{};
    const MetaLogConsumerView view = log.view();
    CRUCIBLE_TEST_ASSERT(kTest, mint_published_run(view, MetaIndex{4096}, MetaIndex{4097}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, mint_published_run(view, MetaIndex{0}, MetaIndex{0}).is_some());
    const ::fixy::FixedArray<TensorMeta, 4> records{crucible::test::synthetic_meta(SyntheticAddress{0x5000}),
                                                    crucible::test::synthetic_meta(SyntheticAddress{0x6000}),
                                                    crucible::test::synthetic_meta(SyntheticAddress{0x7000}),
                                                    crucible::test::synthetic_meta(SyntheticAddress{0x8000})};
    CRUCIBLE_TEST_ASSERT(kTest, log.try_append(mint_meta_run(records.view())) == MetaIndex{0});
    CRUCIBLE_TEST_ASSERT(kTest, mint_published_run(view, MetaIndex{0}, MetaIndex{5}).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, mint_published_run(view, MetaIndex{3}, MetaIndex{2}).is_none());
    log.release_to(MetaIndex{2});
    CRUCIBLE_TEST_ASSERT(kTest, mint_published_run(view, MetaIndex{1}, MetaIndex{3}).is_none());
    const PublishedRun live = mint_published_run(view, MetaIndex{2}, MetaIndex{4}).expect("the log holds 2 and 3");
    CRUCIBLE_TEST_ASSERT(kTest, live.count() == 2 && live.holds(MetaIndex{3}) && !live.holds(MetaIndex{4})
                                    && !live.holds(MetaIndex{1}));
    CRUCIBLE_TEST_ASSERT(kTest, view->copy_record(live, MetaIndex{3}).data_ptr
                                    == crucible::test::synthetic_meta(SyntheticAddress{0x8000}).data_ptr);
    ::fixy::check::pass(kTest, "  test_published_run_holds_only_live_records: PASSED\n");
}

// The largest run goes into the smallest log from a slot in the middle, so it
// wraps, and each record is different.  So a record in a wrong slot, or a part
// of the wrong length, shows.
static void test_largest_run_wraps(::fixy::TestRunnerCtx const& test) {
    constexpr uint64_t kStart = 5 * MetaLog::MIN_CAPACITY + 777;
    static_assert(MetaLog::MIN_CAPACITY == kMostMetaRunRecords);
    ::fixy::HeapArray<TensorMeta> const records = ::fixy::mint_heap_array_with<TensorMeta>(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<TensorMeta>::constant<kMostMetaRunRecords>(),
        [](std::size_t position) noexcept {
            return crucible::test::synthetic_meta(SyntheticAddress{(uint64_t{position} + 1) * 64});
        });
    crucible::test::OpenLog log{crucible::MetaIndex{kStart}, ::fixy::ByteCount{0}};
    CRUCIBLE_TEST_ASSERT(test, log.capacity() == kMostMetaRunRecords);
    CRUCIBLE_TEST_ASSERT(test, log.try_append(mint_checked_meta_run(records.view())) == crucible::MetaIndex{kStart});
    uint64_t position = kStart;
    for (TensorMeta const& expected : records.view())
        CRUCIBLE_TEST_ASSERT(test, log.copy_record(crucible::MetaIndex{position++}).data_ptr == expected.data_ptr
                                       && "a record of the largest run stands in a wrong slot");
    ::fixy::check::pass(test, "  test_largest_run_wraps:         PASSED\n");
}

// A run of more records than one append takes ends the process at the checked
// door, and the largest run passes.  It fills the smallest log, which then
// refuses one record more.  The refusal of the door runs in a child.  A run of
// a fixed extent past the largest one does not compile
// (neg_meta_run_fixed_extent_past_capacity).
static void test_checked_meta_run_refuses_more_than_the_largest_run(::fixy::TestRunnerCtx const& test) {
    const ::fixy::HeapArray<TensorMeta> records =
        ::fixy::mint_heap_array(::foundation::effects::testing::test().alloc,
                                ::fixy::HeapCount<TensorMeta>::constant<kMostMetaRunRecords + 1>(),
                                crucible::test::synthetic_meta(SyntheticAddress{0x9000}));
    const ::fixy::View<const TensorMeta> all = records.view();
    const MetaRun full =
        mint_checked_meta_run(all.window(0, kMostMetaRunRecords).expect("the array holds one record more"));
    CRUCIBLE_TEST_ASSERT(test, full.view().size() == kMostMetaRunRecords);
    crucible::test::OpenLog log{crucible::MetaIndex{0}, ::fixy::ByteCount{0}};
    CRUCIBLE_TEST_ASSERT(test, log.capacity() == kMostMetaRunRecords && log.try_append(full).is_valid());
    CRUCIBLE_TEST_ASSERT(test, log.copy_record(crucible::MetaIndex{kMostMetaRunRecords - 1}).data_ptr
                                   == (*all.get(0).expect("the array holds a record")).data_ptr);
    CRUCIBLE_TEST_ASSERT(
        test, !log.try_append(mint_checked_meta_run(all.window(0, 1).expect("the array holds a record"))).is_valid());
    CRUCIBLE_TEST_ASSERT(test, log.refused_ops() == 1 && log.refused_records() == 1);
    ::fixy::check::expect_dies(
        test, [all] noexcept { (void)mint_checked_meta_run(all); },
        ::fixy::TextView{"one append of the log takes at most kMostMetaRunRecords records"});
    ::fixy::check::pass(test, "  test_checked_meta_run_refuses: PASSED\n");
}

// A full log whose reader releases a part of one turn takes as many records as
// the part has, one at a time, and refuses the next one.  The room ends inside
// a turn that the writer entered, so the end of that turn is no room.
static void test_room_can_end_inside_a_turn(::fixy::TestRunnerCtx const& test) {
    constexpr ::fixy::FixedArray<uint64_t, 2> kReleases{100, 250};
    const ::fixy::HeapArray<TensorMeta> records = ::fixy::mint_heap_array(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<TensorMeta>::constant<kMostMetaRunRecords>(),
        crucible::test::synthetic_meta(SyntheticAddress{0xA000}));
    const ::fixy::View<const TensorMeta> all = records.view();
    const MetaRun one = mint_checked_meta_run(all.window(0, 1).expect("the array holds a record"));
    crucible::test::OpenLog log{crucible::MetaIndex{0}, ::fixy::ByteCount{0}};
    CRUCIBLE_TEST_ASSERT(test, log.capacity() == kMostMetaRunRecords);
    CRUCIBLE_TEST_ASSERT(test, log.try_append(mint_checked_meta_run(all)).is_valid());
    uint64_t oldest = 0;
    for (uint64_t const released : kReleases) {
        log.release_to(crucible::MetaIndex{released});
        for (; oldest < released; ++oldest)
            CRUCIBLE_TEST_ASSERT(test, log.try_append(one) == crucible::MetaIndex{kMostMetaRunRecords + oldest});
        CRUCIBLE_TEST_ASSERT(test, !log.try_append(one).is_valid() && "the log took a record with no room for it");
    }
    ::fixy::check::pass(test, "  test_room_can_end_inside_a_turn: PASSED\n");
}

// advance_meta_index gives a position past a run only from a position of the
// log.  The index none is no position, and a sum past the width of a counter
// is no position either.  Each refusal runs in a child.
static void test_advance_meta_index_refuses_no_position(::fixy::TestRunnerCtx const& test) {
    constexpr crucible::ValidMetaAppendCount kThree =
        ::fixy::mint_refined<crucible::ValidMetaAppendCount::predicate_type{},
                             crucible::ValidMetaAppendCount::value_type>(3u);
    CRUCIBLE_TEST_ASSERT(test, crucible::advance_meta_index(crucible::MetaIndex{4}, kThree) == crucible::MetaIndex{7});
    ::fixy::check::expect_dies(
        test, [] noexcept { (void)crucible::advance_meta_index(crucible::MetaIndex::none(), kThree); },
        ::fixy::TextView{"foundation: contract violation: start.is_valid()"});
    ::fixy::check::expect_dies(
        test, [] noexcept { (void)crucible::advance_meta_index(crucible::MetaIndex{~uint64_t{0} - 1}, kThree); },
        ::fixy::TextView{"foundation: fatal: strict_add got 18446744073709551614 and 3"});
    ::fixy::check::pass(test, "  test_advance_meta_index_refuses_no_position: PASSED\n");
}

// release_to moves the tail to a floor past it, and a floor at or before the
// tail moves nothing.  A floor past the head ends the process, because the
// producer wrote no record at the slots before it.  The refusal runs in a
// child.
static void test_release_to_moves_the_tail_forward_only(::fixy::TestRunnerCtx const& test) {
    crucible::test::OpenLog log{};
    const ::fixy::FixedArray<TensorMeta, 4> records{crucible::test::synthetic_meta(SyntheticAddress{0x5000}),
                                                    crucible::test::synthetic_meta(SyntheticAddress{0x6000}),
                                                    crucible::test::synthetic_meta(SyntheticAddress{0x7000}),
                                                    crucible::test::synthetic_meta(SyntheticAddress{0x8000})};
    CRUCIBLE_TEST_ASSERT(test, log.try_append(mint_meta_run(records.view())) == ::crucible::MetaIndex{0});
    log.release_to(::crucible::MetaIndex{3});
    CRUCIBLE_TEST_ASSERT(test, log.total_released() == ::crucible::MetaIndex{3});
    log.release_to(::crucible::MetaIndex{1});
    CRUCIBLE_TEST_ASSERT(test, log.total_released() == ::crucible::MetaIndex{3} && "a floor before the tail moved it");
    log.release_to(::crucible::MetaIndex{3});
    CRUCIBLE_TEST_ASSERT(test, log.total_released() == ::crucible::MetaIndex{3} && "a floor at the tail moved it");
    log.release_to(::crucible::MetaIndex{4});
    CRUCIBLE_TEST_ASSERT(test, log.total_released() == ::crucible::MetaIndex{4} && log.size().peek() == 0);
    ::fixy::check::expect_dies(
        test, [&log] noexcept { log.release_to(::crucible::MetaIndex{5}); },
        ::fixy::TextView{"foundation: fatal invariant failed: is_at_or_after(produced(consumer), floor)"});
    ::fixy::check::pass(test, "  test_release_to_forward_only:   PASSED\n");
}

// The producer reads its own head relaxed and publishes with a release
// store.  On a total-store-order machine a missing release would still
// appear to work, so this test exists to pin the ordering: a regression
// reddens here rather than only on a weakly ordered target.
//
// The producer encodes the sequence number into data_ptr, shifted clear
// of small sentinel values, so the consumer can check order, loss and
// duplication from the payload alone.
static void test_spsc_concurrent_integrity() {
    constexpr uint32_t N = 100000;
    crucible::test::OpenLog log{};

    ::fixy::Atomic<bool> producer_done{false};
    ::fixy::Atomic<uint32_t, ::fixy::Counter> lost_spin{0};  // diagnostic only

    auto producer = [&] noexcept {
        for (uint32_t i = 0; i < N; /* advance only on success */) {
            TensorMeta m = crucible::test::synthetic_meta(SyntheticAddress{uint64_t{i + 1} << 16});
            const ::fixy::FixedArray<TensorMeta, 1> record{m};
            auto idx = log.try_append(mint_meta_run(record.view()));
            if (idx.is_valid()) [[likely]] {
                ++i;
            } else {
                // The buffer is full, so back off and let the consumer
                // drain before trying the same index again.
                CRUCIBLE_SPIN_PAUSE;
                static_cast<void>(lost_spin.fetch_add_relaxed(1));
            }
        }
        producer_done.store_release(true);
    };

    auto consumer = [&] noexcept {
        uint32_t next = 0;  // next expected sequence number (0-based)
        while (next < N) {
            const uint32_t avail = log.size().peek();
            if (avail == 0) {
                // The size is re-read after observing the flag.  A
                // producer that appended and then set the flag between
                // the two reads would otherwise be missed.
                if (producer_done.load_acquire() && log.size().peek() == 0) {
                    break;
                }
                CRUCIBLE_SPIN_PAUSE;
                continue;
            }
            for (uint32_t k = 0; k < avail; ++k) {
                const TensorMeta m = log.copy_record(MetaIndex{next + k});
                const ::fixy::Option<TensorDataKey> expected =
                    mint_synthetic_data_ptr(SyntheticAddress{uint64_t{next + k + 1} << 16});
                CRUCIBLE_TEST_ASSERT(kTest, m.data_ptr == expected);
                // The remaining fields are identical in every record,
                // so they carry no sequence information.  They are
                // checked anyway: a torn read shows up here.
                CRUCIBLE_TEST_ASSERT(kTest, ::crucible::raw_tensor_dim(m.sizes[0]) == 128);
                CRUCIBLE_TEST_ASSERT(kTest, ::crucible::raw_tensor_dim(m.sizes[1]) == 256);
                CRUCIBLE_TEST_ASSERT(kTest, m.dtype == ScalarType::Float);
                CRUCIBLE_TEST_ASSERT(kTest, m.device_type == DeviceType::CUDA);
            }
            log.release_to(::crucible::MetaIndex{next + avail});
            next += avail;
        }
        CRUCIBLE_TEST_ASSERT(kTest, next == N);  // nothing was lost and nothing repeated
    };

    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "the producer and the consumer share the log on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(producer), std::move(consumer))
        .expect("the thread door starts the producer and the consumer");
    ::fixy::check::pass(kTest,
                        "  test_spsc_integrity:            PASSED "
                        "(N={}, producer_spins={})\n",
                        N, lost_spin.load_acquire());
}

// Only the accepting legs of the row-typed facade run here.  The facade
// reads the row and the source of the context of the caller.  A context whose
// row is not empty, or whose source permits an atom, fails to compile, in the
// concept below and in the fixtures.

[[nodiscard]] constexpr ::fixy::HotFgCtx grant_pure() noexcept { return ::foundation::effects::testing::foreground(); }

template <typename CtxT>
concept AppendsPure =
    requires(MetaLog::Producer& log, CtxT const& ctx, MetaRun metas) { MetaLog::try_append_pure(ctx, log, metas); };
static_assert(AppendsPure<::fixy::HotFgCtx>);
static_assert(!AppendsPure<::fixy::TestRunnerCtx>);
static_assert(!AppendsPure<::fixy::BgDrainCtx>);
static_assert(!AppendsPure<::foundation::effects::Ctx<::foundation::effects::Init, ::foundation::effects::Row<>>>);
static_assert(!AppendsPure<::foundation::effects::Ctx<::foundation::effects::Test, ::foundation::effects::Row<>>>);

static void test_try_append_pure() {
    namespace eff = ::fixy;

    {
        crucible::test::OpenLog log{};
        TensorMeta m = crucible::test::synthetic_meta(SyntheticAddress{0xA0});
        const ::fixy::FixedArray<TensorMeta, 1> record{m};
        auto idx = log.try_append_pure(grant_pure(), mint_meta_run(record.view()));
        CRUCIBLE_TEST_ASSERT(kTest, idx.is_valid());
        CRUCIBLE_TEST_ASSERT(kTest, idx.raw() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, log.size().peek() == 1);
        const TensorMeta got = log.copy_record(idx);
        CRUCIBLE_TEST_ASSERT(kTest, got.data_ptr == m.data_ptr);
    }

    {
        crucible::test::OpenLog log{};
        TensorMeta m1 = crucible::test::synthetic_meta(SyntheticAddress{0xB0});
        TensorMeta m2 = crucible::test::synthetic_meta(SyntheticAddress{0xC0});
        const ::fixy::FixedArray<TensorMeta, 1> first_record{m1};
        const ::fixy::FixedArray<TensorMeta, 1> second_record{m2};
        auto idx1 = log.try_append_pure(grant_pure(), mint_meta_run(first_record.view()));
        auto idx2 = log.try_append_pure(grant_pure(), mint_meta_run(second_record.view()));
        CRUCIBLE_TEST_ASSERT(kTest, idx1.is_valid() && idx2.is_valid());
        CRUCIBLE_TEST_ASSERT(kTest, idx1.raw() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, idx2.raw() == 1);
        CRUCIBLE_TEST_ASSERT(kTest, log.size().peek() == 2);
    }

    // Interleaved calls share one index sequence with no gap and no
    // repeat, which is what shows the facade forwards into the same
    // storage rather than keeping a second one.
    {
        crucible::test::OpenLog log{};
        TensorMeta m = crucible::test::synthetic_meta(SyntheticAddress{0xD0});
        const ::fixy::FixedArray<TensorMeta, 1> record{m};
        auto i0 = log.try_append(mint_meta_run(record.view()));  // index 0
        auto i1 = log.try_append_pure(grant_pure(), mint_meta_run(record.view()));  // index 1
        auto i2 = log.try_append(mint_meta_run(record.view()));  // index 2
        auto i3 = log.try_append_pure(grant_pure(), mint_meta_run(record.view()));  // index 3
        CRUCIBLE_TEST_ASSERT(kTest, i0.raw() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, i1.raw() == 1);
        CRUCIBLE_TEST_ASSERT(kTest, i2.raw() == 2);
        CRUCIBLE_TEST_ASSERT(kTest, i3.raw() == 3);
        CRUCIBLE_TEST_ASSERT(kTest, log.size().peek() == 4);
    }

    // The aliases below are what production callers name, so each is
    // pinned on the side of the purity fence it belongs on.  A change
    // that moved one across would otherwise surface only as a
    // negative-compile fixture flipping.
    static_assert(eff::IsPure<eff::Row<>>);
    static_assert(eff::IsPure<eff::PureRow>);
    static_assert(!eff::IsPure<eff::DivRow>);  // carries Div
    static_assert(!eff::IsPure<eff::Row<eff::Effect::IO>>);
    static_assert(!eff::IsPure<eff::Row<eff::Effect::Bg>>);

    ::fixy::check::pass(kTest, "  test_try_append_pure: PASSED\n");
}

// The interleaving check above is single-threaded, which cannot see a
// hidden atomic or a weaker ordering inside the facade.  This repeats
// the concurrent scenario with the producer driven entirely through the
// row-typed entry point; the consumer side is unchanged.

static void test_try_append_pure_concurrent() {
    constexpr uint32_t N = 50000;
    crucible::test::OpenLog log{};

    ::fixy::Atomic<bool> producer_done{false};
    ::fixy::Atomic<uint32_t, ::fixy::Counter> lost_spin{0};

    auto producer = [&] noexcept {
        for (uint32_t i = 0; i < N; /* advance only on success */) {
            TensorMeta m = crucible::test::synthetic_meta(SyntheticAddress{uint64_t{i + 1} << 16});
            const ::fixy::FixedArray<TensorMeta, 1> record{m};
            auto idx = log.try_append_pure(grant_pure(), mint_meta_run(record.view()));
            if (idx.is_valid()) [[likely]] {
                ++i;
            } else {
                CRUCIBLE_SPIN_PAUSE;
                static_cast<void>(lost_spin.fetch_add_relaxed(1));
            }
        }
        producer_done.store_release(true);
    };

    auto consumer = [&] noexcept {
        uint32_t next = 0;
        while (next < N) {
            const uint32_t avail = log.size().peek();
            if (avail == 0) {
                if (producer_done.load_acquire() && log.size().peek() == 0) {
                    break;
                }
                CRUCIBLE_SPIN_PAUSE;
                continue;
            }
            for (uint32_t k = 0; k < avail; ++k) {
                const TensorMeta m = log.copy_record(MetaIndex{next + k});
                const ::fixy::Option<TensorDataKey> expected =
                    mint_synthetic_data_ptr(SyntheticAddress{uint64_t{next + k + 1} << 16});
                CRUCIBLE_TEST_ASSERT(kTest, m.data_ptr == expected);
                CRUCIBLE_TEST_ASSERT(kTest, ::crucible::raw_tensor_dim(m.sizes[0]) == 128);
                CRUCIBLE_TEST_ASSERT(kTest, ::crucible::raw_tensor_dim(m.sizes[1]) == 256);
                CRUCIBLE_TEST_ASSERT(kTest, m.dtype == ScalarType::Float);
                CRUCIBLE_TEST_ASSERT(kTest, m.device_type == DeviceType::CUDA);
            }
            log.release_to(::crucible::MetaIndex{next + avail});
            next += avail;
        }
        CRUCIBLE_TEST_ASSERT(kTest, next == N);
    };

    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "the producer and the consumer share the log on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(producer), std::move(consumer))
        .expect("the thread door starts the producer and the consumer");
    ::fixy::check::pass(kTest,
                        "  test_try_append_pure_concurrent: "
                        "PASSED (N={}, producer_spins={})\n",
                        N, lost_spin.load_acquire());
}

// A tail of count data scalars with the values base, base + 1, and so on, at
// the positions from 5, for the op at the ring position position.
[[nodiscard]] static ScalarTail tail_of(uint32_t count, int64_t base, uint64_t position) {
    ScalarTail tail{};
    for (uint32_t index = 0; index < count; ++index)
        CRUCIBLE_TEST_ASSERT(kTest, tail.try_append(base + index,
                                                    ::fixy::narrow<uint8_t>(5 + index).expect("a test tail is short"),
                                                    ScalarType2::FLOAT));
    tail.set_trace_position(TracePosition{position});
    return tail;
}

// The tail ring: a tail goes in at the head and comes back by its index, with
// each of its scalars and its ring position.  A full ring refuses a tail
// until the consumer releases one, and a reset empties the ring.  A tail
// holds at most kTailValueCapacity data scalars.
static void test_tail_ring_appends_copies_and_releases() {
    ScalarTail full{};
    for (uint32_t index = 0; index < crucible::kTailValueCapacity; ++index)
        CRUCIBLE_TEST_ASSERT(
            kTest, full.try_append(index, ::fixy::narrow<uint8_t>(index).expect("a tail is short"), ScalarType2::INT));
    CRUCIBLE_TEST_ASSERT(kTest,
                         !full.try_append(99, 99, ScalarType2::INT) && full.size() == crucible::kTailValueCapacity);

    crucible::test::OpenLog log{};
    CRUCIBLE_TEST_ASSERT(kTest, log.try_append_tail(tail_of(3, 40, 7)) && log.try_append_tail(tail_of(1, 50, 9)));
    CRUCIBLE_TEST_ASSERT(kTest, log.tails_produced() == TailRecord{2} && log.tails_released() == TailRecord{0});
    const ScalarTail first = log.copy_tail(TailRecord{0});
    CRUCIBLE_TEST_ASSERT(kTest, first == tail_of(3, 40, 7) && first.trace_position() == TracePosition{7});
    CRUCIBLE_TEST_ASSERT(kTest, first.slot(::fixy::index<2>()).value == 42
                                    && first.slot(::fixy::index<2>()).position == 7
                                    && first.slot(::fixy::index<2>()).tag == ScalarType2::FLOAT);
    CRUCIBLE_TEST_ASSERT(kTest, log.copy_tail(TailRecord{1}).trace_position() == TracePosition{9});

    // Fill the ring, then release one tail to free one record.
    for (uint64_t index = 2; index < MetaLog::TAIL_CAPACITY; ++index)
        CRUCIBLE_TEST_ASSERT(kTest, log.try_append_tail(tail_of(1, 0, index)));
    CRUCIBLE_TEST_ASSERT(kTest, !log.try_append_tail(tail_of(1, 0, 0)) && "a full ring refuses a tail");
    CRUCIBLE_TEST_ASSERT(kTest, log.tails_produced() == TailRecord{MetaLog::TAIL_CAPACITY}
                                    && log.copy_tail(TailRecord{0}) == first && "a refused tail changed the ring");
    log.release_tails_to(TailRecord{1});
    CRUCIBLE_TEST_ASSERT(kTest, log.tails_released() == TailRecord{1} && log.try_append_tail(tail_of(2, 70, 100)));
    CRUCIBLE_TEST_ASSERT(kTest, log.copy_tail(TailRecord{MetaLog::TAIL_CAPACITY}) == tail_of(2, 70, 100)
                                    && "the new tail takes the record of the released one");

    log.reset();
    CRUCIBLE_TEST_ASSERT(kTest, log.tails_produced() == TailRecord{0} && log.tails_released() == TailRecord{0});
    CRUCIBLE_TEST_ASSERT(kTest, log.try_append_tail(tail_of(1, 1, 1)) && log.tails_produced() == TailRecord{1});
    ::fixy::check::pass(kTest, "  test_tail_ring:                 PASSED\n");
}

// A reset frees the segment of each tail turn.  The tails fill each page of them, so the
// segments are ready, and a log at rest gives the pages of each one back.  A segment that the
// reset loses gives nothing back.  The constructor makes some segments of the records ready, and a
// log at rest first gives them back, in as many steps as a log with no tail.
static void test_reset_frees_the_segments_of_the_tails() {
    constexpr uint64_t kTurns = 3;
    const auto count_give_back_steps = [](crucible::test::OpenLog& resting) noexcept {
        uint64_t steps = 0;
        while (resting.give_back_step())
            ++steps;
        return steps;
    };
    crucible::test::OpenLog bare{};
    crucible::test::OpenLog log{};
    for (uint64_t index = 0; index < kTurns * MetaLog::TAIL_SEGMENT; ++index)
        CRUCIBLE_TEST_ASSERT(kTest, log.try_append_tail(tail_of(1, 0, index)));
    log.release_tails_to(TailRecord{MetaLog::TAIL_SEGMENT / 2});
    const uint64_t bare_steps = count_give_back_steps(bare);
    CRUCIBLE_TEST_ASSERT(kTest, count_give_back_steps(log) == bare_steps && "a live tail lost its segment");
    log.reset();
    CRUCIBLE_TEST_ASSERT(kTest, count_give_back_steps(log) == kTurns && "a reset lost a segment of the tails");
    ::fixy::check::pass(kTest, "  test_reset_frees_the_tails:     PASSED\n");
}

// A copy of a tail past the head, or of a released tail, ends the process in
// each build.
static void test_copy_tail_refuses_an_index_outside_the_ring(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            crucible::test::OpenLog log{};
            static_cast<void>(log.copy_tail(TailRecord{0}));
        },
        ::fixy::TextView{"foundation: fatal invariant failed: raw < tail_head_.get()"});
    ::fixy::check::pass(test, "  test_copy_tail_refuses_outside:  PASSED\n");
}

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_copy_tail_refuses_an_index_outside_the_ring(test);
    // First, while the test process has one thread: the refused copy runs in
    // a child process.
    test_copy_run_refuses_a_run_longer_than_the_buffer(test);
    test_advance_meta_index_refuses_no_position(test);
    test_checked_meta_run_refuses_more_than_the_largest_run(test);
    test_largest_run_wraps(test);
    test_room_can_end_inside_a_turn(test);
    test_release_to_moves_the_tail_forward_only(test);
    test_empty_state();
    test_a_refused_policy_changes_no_record();
    test_published_run_holds_only_live_records();
    test_single_append_returns_index_zero();
    test_batch_append_and_monotonic();
    test_tail_advance_frees_capacity();
    test_reset_zeroes_both_pointers();
    test_copy_run_across_the_end();
    test_walk_run_lends_the_records_in_their_order();
    test_counters_pass_two_to_the_32();
    test_spsc_concurrent_integrity();
    test_try_append_pure();
    test_try_append_pure_concurrent();
    test_tail_ring_appends_copies_and_releases();
    test_reset_frees_the_segments_of_the_tails();
    ::fixy::check::pass(test, "test_meta_log: all groups passed\n");
    return 0;
}
