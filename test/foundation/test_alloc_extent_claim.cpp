// The claim of an extent of a chunk source (the claim of an extent of
// foundation/alloc/Window.h).
//
//   - A commit that finds the claim of a winner of its own process waits.
//     When the winner gives the claim back, the wait wakes, the waiter claims
//     the extent, and its commit succeeds.
//   - A child of a fork in the middle of a claim finds the mark of its
//     parent, which no thread of the child ends.  Its commit takes the claim
//     over that mark and succeeds, and does not wait for ever.  The same holds
//     when the thread of the parent wrote the range of the extent already.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Window.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkSourceTesting.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Fork.h>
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

constexpr std::size_t kWindowBytes = std::size_t{4} << 30;

// The end of a child whose commit took the claim over the mark of its parent.
constexpr core::TextView kChildCommitted{"the child committed over the stopped claim of its parent"};

[[nodiscard]] alloc::Window reserve_test_window() noexcept {
    alloc::WindowDiagnostic diagnostic{};
    return alloc::reserve_window(os::ReserveCap{kWindowBytes}, core::to(diagnostic))
        .expect("the ladder gives a window of 4 GiB under the cap");
}

// The first chunk of the window, which is no guard chunk.
inline constexpr alloc::ChunkIndex kFirstChunk{0};

// One when the waiter starts its commit, and one when its commit succeeded.
constinit core::Atomic<std::uint32_t> waiter_started{0};
constinit core::Atomic<std::uint32_t> waiter_committed{0};

// The waiter: its commit finds the claim of the test, and waits.
template <::foundation::brand::IsBrand Brand>
struct Waiter {
    core::Ref<alloc::ChunkSource, Brand> shared_source;

    void operator()() const noexcept {
        waiter_started.store_release(1);
        bool const is_ok = shared_source->commit_extent_of(kFirstChunk).is_ok();
        waiter_committed.store_release(is_ok ? 1U : 0U);
    }
};

// The winner of the test: once the waiter starts, it gives the claim back.
template <::foundation::brand::IsBrand Brand>
struct Freer {
    core::Ref<alloc::ChunkSource, Brand> shared_source;

    void operator()() const noexcept {
        while (waiter_started.load_acquire() == 0) {
            CRUCIBLE_SPIN_PAUSE;
        }
        TestRunnerCtx const test{::foundation::effects::testing::test()};
        ::fixy::pages::free_extent_claim(test, *shared_source, kFirstChunk);
    }
};

void freed_claim_wakes_the_waiter(TestRunnerCtx const& test) {
    core::Immortal<alloc::ChunkSource> held_source{};
    auto const shared_source = held_source.fill(reserve_test_window());
    ::fixy::pages::mark_extent_claimed(test, *shared_source, kFirstChunk);
    CRUCIBLE_TEST_ASSERT(test, !shared_source->is_extent_committed(kFirstChunk));
    Waiter waiter{shared_source};
    Freer freer{shared_source};
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, test, "a waiter and a winner share the claim of one extent on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(waiter), std::move(freer))
        .expect("the host starts the two threads of the test");
    CRUCIBLE_TEST_ASSERT(test, waiter_committed.load_acquire() == 1U);
    CRUCIBLE_TEST_ASSERT(test, shared_source->is_extent_committed(kFirstChunk));
    pass(test, "  freed_claim_wakes_the_waiter: PASSED\n");
}

void child_takes_over_a_stopped_claim(TestRunnerCtx const& test) {
    // A fork raises the epoch of its child only after an arm
    // (foundation/os/Fork.h).
    os::arm_fork_epoch().expect("the C library registers the fork handlers of the base");
    alloc::ChunkSource source{reserve_test_window()};
    ::fixy::pages::mark_extent_claimed(test, source, kFirstChunk);
    expect_dies(
        test,
        [&source] noexcept {
            if (source.commit_extent_of(kFirstChunk).is_ok() && source.is_extent_committed(kFirstChunk)) {
                core::fatal("the child committed over the stopped claim of its parent");
            }
        },
        kChildCommitted);
    ::fixy::pages::free_extent_claim(test, source, kFirstChunk);
    CRUCIBLE_TEST_ASSERT(test, source.commit_extent_of(kFirstChunk).is_ok());
    pass(test, "  child_takes_over_a_stopped_claim: PASSED\n");
}

// A fork can come after a thread wrote the range of its extent, and before the word of the
// extent says so.  The child then finds the range and the mark of its parent, and its commit
// succeeds over both.
void child_takes_over_a_claim_with_a_range(TestRunnerCtx const& test) {
    os::arm_fork_epoch().expect("the C library registers the fork handlers of the base");
    alloc::ChunkSource source{reserve_test_window()};
    CRUCIBLE_TEST_ASSERT(test, source.commit_extent_of(kFirstChunk).is_ok());
    ::fixy::pages::mark_extent_claimed(test, source, kFirstChunk);
    CRUCIBLE_TEST_ASSERT(test, !source.is_extent_committed(kFirstChunk));
    expect_dies(
        test,
        [&source] noexcept {
            if (source.commit_extent_of(kFirstChunk).is_ok() && source.is_extent_committed(kFirstChunk)) {
                core::fatal("the child committed over the stopped claim of its parent");
            }
        },
        kChildCommitted);
    pass(test, "  child_takes_over_a_claim_with_a_range: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    freed_claim_wakes_the_waiter(test);
    child_takes_over_a_stopped_claim(test);
    child_takes_over_a_claim_with_a_range(test);
    pass(test, "test_alloc_extent_claim: PASSED\n");
    return 0;
}
