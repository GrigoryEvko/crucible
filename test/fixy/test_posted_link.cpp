// The wait door of one posted link (fixy/concurrent/PostedLink.h): a reader
// thread takes the link, writes the answer through it, clears the slot and
// signals the end, and the door gives Unit.  A refused compare stores nothing
// and calls no wait.  A wait that returns while the slot still names the
// posted object ends the process.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/PostedLink.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace cc = ::fixy::concurrent;

// A request of the frame of the poster.  The reader holds a const borrow of
// it, so the answer and the end are mutable atomic cells.  A request states
// the brand of each link of a slot.
struct RequestBrand {};
struct Request {
    using brand_type = RequestBrand;
    std::uint64_t question = 0;
    mutable core::Atomic<std::uint64_t> answer{};
    mutable core::Atomic<bool> done{};
};

using Link = cc::PostedLink<Request>;

// A reader thread spins until the slot holds a link, writes the answer
// through it, clears the slot, and then signals the end.  The poster gets
// Unit and the answer.
[[nodiscard]] int reader_takes_the_link(::fixy::BgLoadCtx const& ctx) {
    core::Atomic<Link> slot{Link{::fixy::none}};
    core::Atomic<std::uint64_t> answered{};
    auto poster = [&slot, &answered](::fixy::BgLoadCtx const& /*thread_ctx*/) noexcept {
        Request const request{.question = 41};
        auto const wait_for_done = [&request] noexcept {
            while (!request.done.load_acquire()) {
                CRUCIBLE_SPIN_PAUSE;
            }
        };
        if (cc::post_and_wait(slot, Link{::fixy::none}, request, wait_for_done).is_ok()) {
            answered.store_release(request.answer.load_acquire());
        }
    };
    auto reader = [&slot](::fixy::BgLoadCtx const& /*thread_ctx*/) noexcept {
        Link taken = slot.load_acquire();
        while (taken.is_none()) {
            CRUCIBLE_SPIN_PAUSE;
            taken = slot.load_acquire();
        }
        for (core::Ref<Request const, RequestBrand> const& served : taken) {
            served->answer.store_release(served->question + 1);
            slot.store_release(Link{::fixy::none});
            served->done.store_release(true);
        }
    };
    if (!::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(poster), std::move(reader))
             .is_ok()) {
        return 1;
    }
    return answered.load_acquire() == 42 ? 0 : 2;
}

// A slot that holds a different value refuses the compare: the door stores
// nothing, calls no wait, and gives the value that the slot held.
[[nodiscard]] int refused_compare_calls_no_wait() {
    Request const held{.question = 1};
    Request const posted{.question = 2};
    core::Atomic<Link> slot{::fixy::some(::fixy::to(held))};
    core::Atomic<std::uint64_t> waits{};
    auto const count_waits = [&waits] noexcept { static_cast<void>(waits.fetch_add_acq_rel(1)); };
    if (cc::post_and_wait(slot, Link{::fixy::none}, posted, count_waits).is_ok()) {
        return 1;
    }
    if (waits.load_acquire() != 0) {
        return 2;
    }
    return ::fixy::same_target(slot.load_acquire(), ::fixy::some(::fixy::to(held))) ? 0 : 3;
}

// A wait that returns while the slot still names the posted object ends the
// process: no reader cleared the slot.
[[nodiscard]] int wait_with_the_link_held_ends_the_process() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            Request const request{.question = 3};
            core::Atomic<Link> slot{Link{::fixy::none}};
            static_cast<void>(cc::post_and_wait(slot, Link{::fixy::none}, request, [] noexcept {}));
        },
        ::fixy::TextView{"post_and_wait: the slot still names the posted object after the wait"});
    return 0;
}

}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    if (const int failed = reader_takes_the_link(ctx); failed != 0) return 10 + failed;
    if (const int failed = refused_compare_calls_no_wait(); failed != 0) return 20 + failed;
    if (const int failed = wait_with_the_link_held_ends_the_process(); failed != 0) return 30 + failed;
    return 0;
}
