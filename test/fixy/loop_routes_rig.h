#pragma once

// The right programs of the four parallel loops of fixy/concurrent/Spawn.h, for the
// tests that run them on each route.
//
// A runner keeps the body and the runs of the inputs in the state of its loop.  The
// host judges that state by its type, so a state that names a part as writable
// refuses a right loop.  Only a program with that loop, those parts, that body and
// those inputs shows it.  So the tests run each loop with each of these:
//   Independent parts of a host, and waiting parts
//   A body that owns nothing, and on waiting parts also a body that owns a Ref by
//   value.  The Ref names an Atomic, and a body can wait on it, so independent parts
//   refuse it
//   No input, and an input of each kind that the loop admits
// One object with each route is larger than an object of the build may be, so each
// test takes some of the routes.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/core/Strided.h>
#include <foundation/core/Walk.h>

#include <cstddef>

#include "stored_borrow_rig.h"

namespace loop_routes_rig {

namespace rig = stored_borrow_rig;
namespace core = ::foundation::core;
namespace cc = ::fixy::concurrent;
namespace spawn = ::fixy::spawn;
using Count = core::Atomic<int>;
using Items = ::fixy::HeapArray<float>;
using Run = ::fixy::View<float const>;

inline constexpr ::fixy::TestRunnerCtx kTestRunner{rig::eff::testing::test()};
[[nodiscard]] constexpr rig::PoolCtx grant_pool() noexcept { return rig::PoolCtx{rig::eff::testing::bg()}; }
inline constexpr std::size_t kParts = 8;
inline constexpr std::size_t kUnits = 64;
// A budget past each cache.  With the facts of a host of more than one CPU, the rule
// gives it more than one range.
inline constexpr cc::WorkBudget kLargeBudget{.read_bytes = std::size_t{1} << 40U};
inline constexpr core::GrainPlan<1> kPlan{::fixy::ElementCount{kUnits}};

// The tag of a region that the shards read beside the written one.
struct ReadBeside {
    using permission_row = rig::eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

struct OwnsNothing {
    void count(std::size_t /*units*/) const noexcept {}
};
template <::foundation::brand::IsBrand Brand>
struct OwnsARef {
    core::Ref<Count, Brand> total;
    void count(std::size_t units) const noexcept {
        static_cast<void>(total->fetch_add_acq_rel(::fixy::narrow<int>(units).expect("a part holds few units")));
    }
};

[[nodiscard]] inline float sum_of(Run const& run) noexcept {
    float sum = 0.0F;
    for (float const value : run)
        sum += value;
    return sum;
}
[[nodiscard]] inline float sum_of(core::StridedView<float const, 1> const& run) noexcept {
    float sum = 0.0F;
    static_cast<void>(::fixy::walk([&sum](float const& value) noexcept { sum += value; }, run));
    return sum;
}

void write_each(auto& part, float written) noexcept {
    for (float& element : part)
        element = written;
}

// Each input holds ones.  A shard and a grain write 1 and the sum of each input.  A
// cut gets a part of each window, so it writes 1 and the mean of each part.
template <class Held>
struct ShardBody {
    Held held;
    void operator()(auto shard, auto /*place*/, auto const&... inputs) const noexcept {
        write_each(shard, (1.0F + ... + sum_of(inputs)));
        held.count(shard.size());
    }
};
template <class Held>
struct CutBody {
    Held held;
    void operator()(auto part, auto const&... windows) const noexcept {
        write_each(part, 1.0F);
        [[maybe_unused]] float const units = sum_of(part.view());
        write_each(part, (1.0F + ... + (sum_of(windows) / units)));
        held.count(part.size());
    }
};
template <class Held>
struct GrainBody {
    Held held;
    void operator()(auto range, auto... outputs) const noexcept {
        float const written = 1.0F + sum_of(range.run());
        auto out = std::move(range).take_out();
        write_each(out, written);
        (write_each(outputs, written), ...);
        held.count(out.size());
    }
};

inline void check_each_is(Items const& items, float expected) noexcept {
    CRUCIBLE_FATAL_INVARIANT(items.view().size() == kUnits);
    for (float const item : items)
        CRUCIBLE_FATAL_INVARIANT(!(item < expected) && !(item > expected));
}

void check_shard_loops(auto const& make_parts, auto const& held, float expected, auto const&... inputs) noexcept {
    Items const fixed =
        ::fixy::with_region<rig::Written>(rig::make_items(), [&make_parts, &held, &inputs...](auto region) noexcept {
            return spawn::mint_parallel_for<kParts>(grant_pool(), make_parts(), kLargeBudget, std::move(region),
                                                    spawn::reads(inputs...), ShardBody{held});
        });
    check_each_is(fixed, expected);
    Items const counted =
        ::fixy::with_region<rig::Written>(rig::make_items(), [&make_parts, &held, &inputs...](auto region) noexcept {
            return spawn::mint_parallel_for_n(grant_pool(), make_parts(), kLargeBudget, std::move(region),
                                              spawn::ShardCount{kParts}, spawn::reads(inputs...), ShardBody{held});
        });
    check_each_is(counted, expected);
}

// The two loops of shards: with no input, and with an owner, a strided view and a
// region of another tag.  Writes four times kUnits elements.
void check_shard_routes(auto const& make_parts, auto const& held) noexcept {
    check_shard_loops(make_parts, held, 1.0F);
    Items const owner = rig::make_items();
    ::fixy::FixedArray<std::size_t, 1> const sizes{kUnits / 2};
    ::fixy::FixedArray<std::size_t, 1> const strides{2};
    auto const strided = core::mint_strided_view(owner.view(), sizes.view(), strides.view(), 0)
                             .expect("the view of each second element fits the run");
    static_cast<void>(::fixy::with_region<ReadBeside>(
        rig::make_items(), [&make_parts, &held, &owner, &strided](auto beside) noexcept {
            check_shard_loops(make_parts, held, 1.0F + 2.5F * float{kUnits}, owner, strided, beside);
            return beside;
        }));
}

void check_cut_loop(auto const& make_parts, auto const& held, float expected, auto const&... windows) noexcept {
    Items const written = core::with_mut(rig::make_items(), [&make_parts, &held, &windows...](auto out) noexcept {
        auto const result = spawn::for_each_cut(grant_pool(), make_parts(), kLargeBudget, kPlan,
                                                spawn::cuts(std::move(out)), spawn::windows(windows...), CutBody{held});
        CRUCIBLE_FATAL_INVARIANT(result.is_ok());
    });
    check_each_is(written, expected);
}

template <core::GrainInputs Inputs>
void run_grain_loop(auto const& make_parts, auto const& held, Run run, auto slots, auto... outputs) noexcept {
    auto const result =
        spawn::for_each_grain_range<Inputs>(grant_pool(), make_parts(), kLargeBudget, kPlan, run, std::move(slots),
                                            spawn::cuts(std::move(outputs)...), GrainBody{held});
    CRUCIBLE_FATAL_INVARIANT(result.is_ok());
}

// A Run plan that writes its slots.
void check_grain_loop(auto const& make_parts, auto const& held, Run run) noexcept {
    Items const slots = core::with_mut(rig::make_items(), [&make_parts, &held, run](auto written) noexcept {
        run_grain_loop<core::GrainInputs::Run>(make_parts, held, run, std::move(written));
    });
    check_each_is(slots, 1.0F + float{kUnits});
}

// A plan that writes one cut output: a Run plan beside its slots, and a
// RunAndCarries plan, whose slots are the carries that it reads.
template <core::GrainInputs Inputs>
void check_grain_loop_with_an_output(auto const& make_parts, auto const& held, Run run) noexcept {
    static_cast<void>(core::with_mut(rig::make_items(), [&make_parts, &held, run](auto slots) noexcept {
        Items const output =
            core::with_mut(rig::make_items(), [&make_parts, &held, &slots, run](auto written) noexcept {
                run_grain_loop<Inputs>(make_parts, held, run, std::move(slots), std::move(written));
            });
        check_each_is(output, 1.0F + float{kUnits});
    }));
}

// The two loops of ranges: the cut loop with no window and with two windows, and the
// grain loop with each of its plans.  A RunPair plan has no loop, because the grain
// loop takes one run (GrainLoopCall of fixy/concurrent/Spawn.h).  Counts five times
// kUnits elements.
void check_range_routes(auto const& make_parts, auto const& held) noexcept {
    Items const owner = rig::make_items();
    ::fixy::FixedArray<std::size_t, 1> const sizes{kUnits};
    ::fixy::FixedArray<std::size_t, 1> const strides{1};
    auto const window = core::mint_strided_view(owner.view(), sizes.view(), strides.view(), 0)
                            .expect("the view of each element fits the run");
    check_cut_loop(make_parts, held, 1.0F);
    check_cut_loop(make_parts, held, 3.0F, window, window);
    check_grain_loop(make_parts, held, owner.view());
    check_grain_loop_with_an_output<core::GrainInputs::Run>(make_parts, held, owner.view());
    check_grain_loop_with_an_output<core::GrainInputs::RunAndCarries>(make_parts, held, owner.view());
}

}  // namespace loop_routes_rig
