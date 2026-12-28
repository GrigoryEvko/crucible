#pragma once

// The shapes and the runs of the tests of the objects of a scope of
// fixy/concurrent/SlotScope.h: test_concurrent_barrier and
// test_concurrent_phaser.  A run gives each right of the object to a thread.
// Beside those threads it can start one planted thread, which has no right.
//
// Spinners and cores
//   A spin-only wait with more spinners than free cores ends only at the
//   edges of a slice of the scheduler, so its count of instructions follows
//   the load of the host.  So each Spin run takes at most 4 participants,
//   and the shapes of 8, 16 and 24 participants run under SpinThenPark,
//   which parks.  Each shape and each plant keeps a run.  The same hazard in
//   product code, a spinner that waits for a thread that lost its core, is
//   the work of the preemption sign and the back-off of the spin-only waits
//   of the wait budget, so the smaller Spin runs hide nothing that the base
//   leaves open.

#include <fixy/Core.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace slot_rig {

namespace eff = ::foundation::effects;

// The context of the bodies: Block and Nondet admit the park of SpinThenPark
// and the futex of its wake, and Alloc admits the flush of the outbox before
// the park.
using WorkerCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

// A budget of no spin, so each wait of the parking runs parks at once.
using ParkAtOnce = ::fixy::concurrent::SpinThenPark<0>;

inline constexpr std::size_t kMaxThreads = 32;
using Count = ::fixy::thread::BesideCount<kMaxThreads>;
inline constexpr std::uint32_t kRounds = 400;

// Whether a run plants its defect: the object has one slot less than the run has
// threads.
enum class Plant : std::uint8_t {
    none,
    one_short,
};

// The sizes of the groups of a shape, with their count and their sum.
struct Sizes {
    ::fixy::FixedArray<std::uint32_t, kMaxThreads> sizes{};
    std::uint32_t count = 0;
    std::uint32_t total = 0;

    [[nodiscard]] ::fixy::View<std::uint32_t const> view() const noexcept {
        return sizes.view().window(0, count).expect("the count of the groups fits the sizes");
    }
};

// The shape of groups of the sizes that the arguments give.
template <class... Size>
    requires(sizeof...(Size) <= kMaxThreads && (std::same_as<Size, std::uint32_t> && ...))
[[nodiscard]] Sizes sizes_of(Size... list) noexcept {
    Sizes out{};
    auto const add = [&out](std::uint32_t size) noexcept {
        out.sizes.set(::fixy::Index<kMaxThreads>::check(out.count).expect("the list fits the sizes"), size);
        ++out.count;
        out.total += size;
    };
    (add(list), ...);
    return out;
}

// The shape for the plant: the last group holds one participant less.  The
// last group of each planted shape holds two or more.
[[nodiscard]] inline Sizes shape_for(Sizes const& shape, Plant plant) noexcept {
    if (plant == Plant::none) return shape;
    Sizes out = shape;
    ::fixy::Index<kMaxThreads> const last = ::fixy::Index<kMaxThreads>::check(out.count - 1).expect("a group");
    CRUCIBLE_FATAL_INVARIANT(out.sizes.at(last) >= 2);
    out.sizes.set(last, out.sizes.at(last) - 1);
    --out.total;
    return out;
}

// The continuation of a run whose calling thread only joins the threads.  It gives a
// value, as each continuation of run_rights does.
inline constexpr auto kOnlyJoins = []() noexcept { return true; };

// Gives each right of the list to a thread that runs the body.  Beside them, the
// calling thread starts the threads of the plant, none or one, and then runs the
// continuation, which gives a value.  Gives that value.
template <class Rights, class Body, class Planted, class Continuation>
auto run_rights(WorkerCtx const& ctx, Rights&& rights, std::uint32_t planted_count, Body body, Planted planted,
                Continuation continuation) noexcept {
    auto beside = [&ctx, planted_count, planted, continuation]() noexcept {
        return ::fixy::thread::run_beside_each(ctx, ::fixy::thread::ThreadOptions{},
                                               Count::check(planted_count).expect("one plant or none"), planted,
                                               continuation)
            .expect("the door starts the planted thread");
    };
    using Value = decltype(beside());
    return ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(rights), body, beside)
        .match([](Value value) noexcept { return value; },
               [](auto /*refusal*/) noexcept -> Value { ::fixy::fatal("the door starts a thread for each right"); });
}

// Runs the body on a thread and the continuation on the calling thread.  Each of
// the two can own a right.
template <class Body, class Continuation>
void run_two_sides(WorkerCtx const& ctx, Body body, Continuation continuation) noexcept {
    ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(body), std::move(continuation))
        .match([](::fixy::Unit) noexcept {},
               [](auto /*refusal*/) noexcept { ::fixy::fatal("the door starts the one thread"); });
}

}  // namespace slot_rig
