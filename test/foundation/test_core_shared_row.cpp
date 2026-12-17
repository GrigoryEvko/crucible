// Tests of the shared row of foundation/core/SharedRow.h: the objects start
// with their default constructor, a reference at an index names one object
// for the life of the row, and four threads that keep references to the
// objects of one row count in them at the same time.

#include <foundation/core/SharedRow.h>

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Index.h>
#include <foundation/effects/Effect.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>

#include <cstddef>
#include <cstdint>

namespace {

using ::foundation::core::Atomic;
using ::foundation::core::Index;
using ::foundation::core::SharedRow;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// An object that threads share: one counter.
struct Counter final {
    Atomic<std::uint64_t> count{0};
};

constexpr std::size_t kObjects = 8;
using Row = SharedRow<Counter, kObjects>;

[[nodiscard]] Index<kObjects> index_of(std::size_t position) noexcept {
    return Index<kObjects>::check(position).expect("an index of the row");
}

// Each object starts at its default, and a kept reference names the object
// of its index.
void test_a_kept_reference_names_its_object() {
    Row row{};
    Counter& third = row.at(index_of(3));
    for (std::size_t position = 0; position < kObjects; ++position) {
        CRUCIBLE_TEST_ASSERT(kTest, row.at(index_of(position)).count.load_acquire() == 0);
    }
    static_cast<void>(third.count.fetch_add_acq_rel(5));
    Row const& named = row;
    CRUCIBLE_TEST_ASSERT(kTest, named.at(index_of(3)).count.load_acquire() == 5);
    CRUCIBLE_TEST_ASSERT(kTest, named.at(index_of(2)).count.load_acquire() == 0);
    static_cast<void>(row.at(index_of(3)).count.fetch_add_acq_rel(2));
    CRUCIBLE_TEST_ASSERT(kTest, third.count.load_acquire() == 7);
    ::fixy::check::pass(kTest, "  a_kept_reference_names_its_object: PASSED\n");
}

constexpr std::uint64_t kCounts = 10000;

// Four threads keep references to the objects of one row and count in each
// object at the same time, so each object ends at four times the counts.
void test_threads_share_the_objects() {
    Row row{};
    auto const counter_of = [&row]() noexcept {
        return [&row]() noexcept {
            for (std::uint64_t round = 0; round < kCounts; ++round) {
                Counter& object = row.at(index_of(round % kObjects));
                static_cast<void>(object.count.fetch_add_acq_rel(1));
            }
            return true;
        };
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const ends = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, counter_of(), counter_of(),
                                                 counter_of(), counter_of())
                          .expect("the host starts the threads of the test");
    CRUCIBLE_TEST_ASSERT(kTest, ends.at(::fixy::index<0>()) && ends.at(::fixy::index<3>()));
    for (std::size_t position = 0; position < kObjects; ++position) {
        CRUCIBLE_TEST_ASSERT(kTest, row.at(index_of(position)).count.load_acquire() == 4 * kCounts / kObjects);
    }
    ::fixy::check::pass(kTest, "  threads_share_the_objects: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_core_shared_row:\n");
    test_a_kept_reference_names_its_object();
    test_threads_share_the_objects();
    ::fixy::check::pass(kTest, "test_core_shared_row: ALL PASSED\n");
    return 0;
}
