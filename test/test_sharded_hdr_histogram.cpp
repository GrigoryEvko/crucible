// The histogram with one shard for each recording thread of
// crucible/observe/HdrHistogram.h.
//
//   - 8 and 64 threads record known values, and after their join the merged
//     histogram has the total, the percentiles and the mean of the same
//     values recorded serially, the same for each count of threads.
//   - A merge while threads record gives a total that is the sum of its
//     buckets, and no percentile above the largest recorded value.
//   - The difference of two merges is the histogram of the values recorded
//     between them.

#include <crucible/observe/HdrHistogram.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

using Sharded = ::crucible::observe::ShardedHdrHistogram<2, 1000000ull>;
using Plain = Sharded::histogram_type;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The right to merge the shards while the test merges after a join, and in
// the case of a merge while threads record.
constexpr ::foundation::effects::cap::Nondet kNondet = ::foundation::effects::testing::test().nondet;

// The percentiles that the test compares.
constexpr ::fixy::FixedArray<double, 7> kPercentiles{1.0, 25.0, 50.0, 90.0, 99.0, 99.9, 100.0};

// The records of each thread, and the largest value.
inline constexpr std::uint64_t kRecordsPerThread = 2000;
inline constexpr std::uint64_t kLargestValue = 64 * 1000 + kRecordsPerThread;

// The value that thread records at step: each thread records its own range.
[[nodiscard]] constexpr std::uint64_t value_of(std::uint32_t thread, std::uint64_t step) noexcept {
    return std::uint64_t{thread} * 1000 + step;
}

[[nodiscard]] Sharded reserve_sharded() noexcept {
    return ::crucible::observe::reserve_sharded_hdr_histogram<2, 1000000ull>().expect(
        "the host reserves the shards of the test");
}

// Runs body with the index of each of count threads beside the calling
// thread, and runs then on the calling thread at the same time.
template <class Body, class Then>
void on_threads(std::uint32_t count, Body body, Then then) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::ThreadOptions options{};
    options.stack_bytes = std::size_t{256} * 1024;
    ::fixy::thread::run_beside_each(bg, options, ::fixy::Index<65>::check(count).expect("at most 64 threads"),
                                    std::move(body), std::move(then))
        .expect("the host starts the threads of the test");
}

void merged_shards_match_the_serial_record(std::uint32_t threads) {
    Sharded const sharded = reserve_sharded();
    on_threads(
        threads,
        [&sharded](::fixy::thread::BesideIndex index) noexcept {
            sharded.warm();
            for (std::uint64_t step = 0; step < kRecordsPerThread; ++step) {
                sharded.record(Sharded::checked_value(value_of(index.raw(), step)));
            }
        },
        [] noexcept {});
    Plain merged{};
    sharded.merge_into(merged, kNondet);
    Plain serial{};
    for (std::uint32_t thread = 0; thread < threads; ++thread) {
        for (std::uint64_t step = 0; step < kRecordsPerThread; ++step) {
            serial.record(Plain::checked_value(value_of(thread, step)));
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, merged.total_count() == serial.total_count());
    CRUCIBLE_TEST_ASSERT(kTest, merged.total_count() == threads * kRecordsPerThread);
    for (double const pct : kPercentiles) {
        CRUCIBLE_TEST_ASSERT(kTest, merged.percentile(pct) == serial.percentile(pct));
    }
    CRUCIBLE_TEST_ASSERT(kTest, merged.mean() == serial.mean());
    CRUCIBLE_TEST_ASSERT(kTest, merged.std_dev() == serial.std_dev());
    ::fixy::check::pass(kTest, "  merged_shards_match_the_serial_record: PASSED for {} threads\n", threads);
}

// The bucket sum of a histogram, from its nonzero buckets.
[[nodiscard]] std::uint64_t bucket_sum(Plain const& histogram) noexcept {
    std::uint64_t sum = 0;
    static_cast<void>(
        histogram.for_each_nonzero([&sum](Plain::EncodedBucket const& bucket) noexcept { sum += bucket.count; }));
    return sum;
}

void a_merge_while_threads_record_agrees_with_itself() {
    Sharded const sharded = reserve_sharded();
    ::fixy::Atomic<std::uint32_t> recording{8};
    ::fixy::Atomic<std::uint32_t> disagreements{0};
    on_threads(
        8,
        [&sharded, &recording](::fixy::thread::BesideIndex index) noexcept {
            for (std::uint64_t step = 0; step < kRecordsPerThread; ++step) {
                sharded.record(Sharded::checked_value(value_of(index.raw(), step)));
            }
            static_cast<void>(recording.fetch_sub_acq_rel(1));
        },
        [&sharded, &recording, &disagreements] noexcept {
            while (recording.load_acquire() != 0) {
                Plain merged{};
                sharded.merge_into(merged, kNondet);
                if (merged.total_count() != bucket_sum(merged)) static_cast<void>(disagreements.fetch_add_acq_rel(1));
                if (merged.percentile(100.0) > kLargestValue) static_cast<void>(disagreements.fetch_add_acq_rel(1));
            }
        });
    CRUCIBLE_TEST_ASSERT(kTest, disagreements.load_acquire() == 0);
    ::fixy::check::pass(kTest, "  a_merge_while_threads_record_agrees_with_itself: PASSED\n");
}

void the_difference_of_two_merges_is_the_interval() {
    Sharded const sharded = reserve_sharded();
    for (std::uint64_t step = 0; step < 300; ++step) {
        sharded.record(Sharded::checked_value(step));
    }
    Plain first{};
    sharded.merge_into(first, kNondet);
    Plain interval{};
    for (std::uint64_t step = 0; step < 500; ++step) {
        sharded.record(Sharded::checked_value(5000 + step));
        interval.record(Plain::checked_value(5000 + step));
    }
    Plain second{};
    sharded.merge_into(second, kNondet);
    second.subtract_from(first);
    CRUCIBLE_TEST_ASSERT(kTest, second.total_count() == interval.total_count());
    for (double const pct : kPercentiles) {
        CRUCIBLE_TEST_ASSERT(kTest, second.percentile(pct) == interval.percentile(pct));
    }
    ::fixy::check::pass(kTest, "  the_difference_of_two_merges_is_the_interval: PASSED\n");
}

}  // namespace

int main() {
    merged_shards_match_the_serial_record(8);
    merged_shards_match_the_serial_record(64);
    a_merge_while_threads_record_agrees_with_itself();
    the_difference_of_two_merges_is_the_interval();
    ::fixy::check::pass(kTest, "test_sharded_hdr_histogram: PASSED\n");
    return 0;
}
