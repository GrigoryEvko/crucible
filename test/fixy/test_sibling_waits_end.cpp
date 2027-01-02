// A body that waits for a sibling ends on waiting parts, in each of the four loops of
// fixy/concurrent/Spawn.h.  The bodies wait as those of the fixtures do that refuse
// independent parts (sibling_wait_rig.h), so such a fixture fails for its parts alone.
// A loop that runs fewer parts than the call states never ends here.  The reduce of a
// combine that waits gives an error for fewer grains than ranges.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ParallelTree.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/Platform.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Strided.h>
#include <foundation/core/Walk.h>

#include "class_family_rig.h"
#include "sibling_wait_rig.h"

#include <cstddef>
#include <utility>

namespace {

namespace waits = sibling_wait_rig;
namespace core = ::foundation::core;
namespace spawn = ::fixy::spawn;

constexpr ::fixy::TestRunnerCtx kTest{waits::rig::eff::testing::test()};
constexpr ::fixy::concurrent::RangeCount kRanges{2};

void run_the_shard_loops() noexcept {
    waits::Word word{0};
    ::fixy::HeapArray<float> items =
        ::fixy::with_region<waits::rig::Written>(waits::rig::make_items(), [&word](auto region) noexcept {
            return spawn::mint_parallel_for<2>(
                waits::grant_pool(), spawn::waiting_parts(), waits::kBudget, std::move(region), spawn::reads(),
                [&word](auto, auto place) noexcept { waits::wait_or_signal(place.index().raw() == 0, word); });
        });
    waits::Signals signals{};
    items = ::fixy::with_region<waits::rig::Written>(std::move(items), [&signals](auto region) noexcept {
        auto const wait = [&signals](auto, auto spot) noexcept {
            waits::wait_or_signal(spot.index() == 0, signals.started);
        };
        return spawn::mint_parallel_for_n(waits::grant_pool(), spawn::waiting_parts(), waits::kBudget,
                                          std::move(region), spawn::ShardCount{2}, spawn::reads(), wait);
    });
}

[[nodiscard]] bool runs_the_grain_loop() noexcept {
    waits::Word word{0};
    ::fixy::HeapArray<float> const items = waits::rig::make_items();
    ::fixy::View<float const> const run = items.view();
    bool has_run = false;
    static_cast<void>(core::with_mut(waits::rig::make_items(), [&word, run, &has_run](auto slots) noexcept {
        auto const wait = [&word](auto range) noexcept { waits::wait_or_signal(range.first().raw() == 0, word); };
        auto const result = spawn::for_each_grain_range<core::GrainInputs::Run>(
            waits::grant_pool(), spawn::waiting_parts(kRanges), waits::kBudget, waits::kPlan, run, std::move(slots),
            spawn::cuts(), wait);
        has_run = result.is_ok();
    }));
    return has_run;
}

// The window holds the positions of the units, so its sum tells which half a range has.
[[nodiscard]] bool runs_the_cut_loop() noexcept {
    constexpr std::size_t units = 64;
    constexpr float sum_of_first_half = 496.0F;
    waits::Word word{0};
    ::fixy::HeapArray<float> const positions = ::fixy::mint_heap_array_with<float>(
        waits::rig::eff::testing::test().alloc, ::fixy::HeapCount<float>::constant<units>(),
        [](std::size_t position) noexcept { return static_cast<float>(position); });
    ::fixy::FixedArray<std::size_t, 1> const sizes{units};
    ::fixy::FixedArray<std::size_t, 1> const strides{1};
    auto const window = core::mint_strided_view(positions.view(), sizes.view(), strides.view(), 0)
                            .expect("the view of each position fits the run");
    bool has_run = false;
    static_cast<void>(core::with_mut(waits::rig::make_items(), [&word, &window, &has_run](auto out) noexcept {
        auto const wait = [&word](auto, auto const& part) noexcept {
            float sum = 0.0F;
            static_cast<void>(::fixy::walk([&sum](float const& value) noexcept { sum += value; }, part));
            waits::wait_or_signal(!(sum > sum_of_first_half), word);
        };
        auto const result =
            spawn::for_each_cut(waits::grant_pool(), spawn::waiting_parts<2>(), waits::kBudget, waits::kPlan,
                                spawn::cuts(std::move(out)), spawn::windows(window), wait);
        has_run = result.is_ok();
    }));
    return has_run;
}

// Each body arrives, and then it waits until each expected one arrived.
void arrive_and_wait(waits::Word& arrived, int expected) noexcept {
    static_cast<void>(arrived.fetch_add_acq_rel(1));
    while (arrived.load_acquire() < expected) {
        CRUCIBLE_SPIN_PAUSE;
    }
}

[[nodiscard]] ::fixy::HeapArray<float> make_ones(std::size_t count) noexcept {
    return ::fixy::mint_heap_array(waits::rig::eff::testing::test().alloc,
                                   ::fixy::HeapCount<float>::expect_fits(count, "the run of the test fits"), 1.0F);
}

// Each of 17 shards of mint_parallel_for gets a call on a thread of its own, also the 16
// with no element.  The cap of the factor of the parallelism rule is 16.
[[nodiscard]] bool gives_each_shard_a_thread() noexcept {
    waits::Word arrived{0};
    static_cast<void>(::fixy::with_region<waits::rig::Written>(make_ones(1), [&arrived](auto region) noexcept {
        return spawn::mint_parallel_for<17>(waits::grant_pool(), spawn::waiting_parts(), waits::kBudget,
                                            std::move(region), spawn::reads(),
                                            [&arrived](auto, auto) noexcept { arrive_and_wait(arrived, 17); });
    }));
    return arrived.load_acquire() == 17;
}

// A combine that waits for four ranges ends with four grains.  With two grains the reduce
// gives FewerGrainsThanRanges, and no combine runs.  A combine that reaches no cell takes
// one range for each grain.
[[nodiscard]] bool counts_the_grains_of_a_reduce() noexcept {
    namespace cc = ::fixy::concurrent;
    ::fixy::HeapArray<float> const elements = make_ones(cc::parallel_tree_grain * 4);
    ::fixy::View<float const> const run = elements.view();
    ::fixy::View<float const> const half = run.window(0, cc::parallel_tree_grain * 2).expect("half of the run");
    waits::Word arrived{0};
    auto const wait_and_add = [&arrived](float left, float right) noexcept {
        arrive_and_wait(arrived, 4);
        return left + right;
    };
    auto const reduce = [](::fixy::View<float const> part, auto const& combine) noexcept {
        return cc::reduce_by_tree_in_parallel(waits::grant_pool(), spawn::waiting_parts<4>(),
                                              waits::rig::eff::testing::test().alloc, part, combine);
    };
    bool const is_refused = reduce(half, wait_and_add).is_err_and([](core::GrainError const& error) noexcept {
        return error == core::GrainError::FewerGrainsThanRanges;
    });
    bool const is_untouched = arrived.load_acquire() == 0;
    bool const has_waited = reduce(run, wait_and_add).expect("each range has a grain").is_some();
    bool const has_added = reduce(half, [](float left, float right) noexcept { return left + right; }).is_ok();
    return is_refused && is_untouched && has_waited && has_added;
}

// The tag of Nondet and the tally of a waiting combine can come from two places.  Holds is
// the class of the elements.  A run of two grains gives the error, and a run of four ends.
template <class Element, class Combine>
[[nodiscard]] bool keeps_the_ranges(::fixy::HeapArray<Element> const& elements, waits::Tally const& tally,
                                    Combine const& combine) noexcept {
    namespace cc = ::fixy::concurrent;
    ::fixy::View<Element const> const run = elements.view();
    ::fixy::View<Element const> const half = run.window(0, cc::parallel_tree_grain * 2).expect("half of the run");
    auto const reduce = [&combine](::fixy::View<Element const> part) noexcept {
        return cc::reduce_by_tree_in_parallel(waits::grant_pool(), spawn::waiting_parts<4>(),
                                              waits::rig::eff::testing::test().alloc, part, combine)
            .is_ok();
    };
    return !reduce(half) && tally.read(waits::make_tag()) == 0 && reduce(run);
}
[[nodiscard]] bool counts_one_tag_for_a_reduce() noexcept {
    constexpr std::size_t count = ::fixy::concurrent::parallel_tree_grain * 4;
    waits::Tally const first{};
    waits::Tally const second{};
    auto const tag_of_the_elements = [&first](waits::Tagged const& left, waits::Tagged const& right) noexcept {
        waits::add_and_wait(first, left.tag, 4);
        waits::Tagged sum = left;
        sum.value += right.value;
        return sum;
    };
    auto const own_tag = [&second, tag = waits::make_tag()](float left, float right) noexcept {
        waits::add_and_wait(second, tag, 4);
        return left + right;
    };
    return keeps_the_ranges(waits::make_tagged(count), first, tag_of_the_elements)
        && keeps_the_ranges(make_ones(count), second, own_tag);
}

// Only the elements of this reduce lead to the word, so the reduce asks them too.  The
// partials lie in a region of the caller, because a result that holds a borrow leaves no
// frame.
struct[[= ::foundation::transfer::sendable{}]] Linked {
    core::Ref<waits::NamedWord, waits::WordBrand> const word;
    float value = 1.0F;
    constexpr explicit Linked(core::Ref<waits::NamedWord, waits::WordBrand> name) noexcept : word{name} {}
    constexpr Linked(Linked const&) noexcept = default;
    constexpr Linked& operator=(Linked const& other) noexcept {
        value = other.value;
        return *this;
    }
    ~Linked() = default;
};
[[nodiscard]] bool asks_the_elements_of_a_reduce(std::size_t grains) noexcept {
    namespace cc = ::fixy::concurrent;
    waits::NamedWord word{};
    auto const make = [&word](std::size_t count) noexcept {
        return ::fixy::mint_heap_array_with<Linked>(waits::rig::eff::testing::test().alloc,
                                                    ::fixy::HeapCount<Linked>::expect_fits(count, "the run fits"),
                                                    [&word](std::size_t) noexcept { return Linked{core::to(word)}; });
    };
    ::fixy::HeapArray<Linked> const elements = make(cc::parallel_tree_grain * grains);
    bool has_run = false;
    static_cast<void>(::fixy::with_region<waits::rig::Written>(make(grains), [&](auto partials) noexcept {
        auto parts = cc::reduce_by_tree_in_parallel(waits::grant_pool(), spawn::waiting_parts<4>(),
                                                    ::fixy::View<Linked const>{elements.view()}, std::move(partials),
                                                    [](Linked const& left, Linked const&) noexcept {
                                                        arrive_and_wait(left.word->raised, 4);
                                                        return left;
                                                    });
        has_run = parts.value.is_ok();
        return std::move(parts.partials);
    }));
    return has_run;
}

// Waiting parts take elements that hold a cell.  Shard 0 waits for a flag of an input,
// which shard 1 raises.
void wait_through_an_input() noexcept {
    ::fixy::HeapArray<waits::Flag> const flags = waits::make_flags();
    static_cast<void>(::fixy::with_region<waits::rig::Written>(make_ones(2), [&flags](auto region) noexcept {
        return spawn::mint_parallel_for<2>(waits::grant_pool(), spawn::waiting_parts(), waits::kBudget,
                                           std::move(region), spawn::reads(flags),
                                           [](auto, auto place, auto run) noexcept {
                                               for (waits::Flag const& flag : run)
                                                   waits::wait_or_signal(place.index().raw() == 0, flag.raised);
                                           });
    }));
}

// The body borrows only the base of a class family, and the word lies in a member class.
[[nodiscard]] bool ends_a_wait_in_a_class_family() noexcept {
    namespace family = class_family_rig;
    ::fixy::BumpArena<family::Shapes> arena =
        ::fixy::mint_bump_arena<family::Shapes>(::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{4096}});
    family::Shape<family::Flagged> const& shape = *arena.make<family::Flagged>(waits::rig::eff::testing::test().alloc);
    static_cast<void>(::fixy::with_region<waits::rig::Written>(make_ones(2), [&shape](auto region) noexcept {
        return spawn::mint_parallel_for<2>(
            waits::grant_pool(), spawn::waiting_parts(), waits::kBudget, std::move(region), spawn::reads(),
            [&shape](auto, auto place) noexcept {
                waits::wait_or_signal(place.index().raw() == 0, core::expect_member<family::Flagged>(shape)->started);
            });
    }));
    return core::expect_member<family::Flagged>(shape)->started.load_acquire() == 1;
}

// The parts of a stated count keep the options of their threads.
[[nodiscard]] bool keeps_the_options() noexcept {
    ::fixy::thread::ThreadOptions const options{.stack_bytes = std::size_t{3} << 20U};
    spawn::WaitingParts const parts = spawn::waiting_parts_with_options(kTest, options);
    return parts.with_ranges<4>().options().stack_bytes == options.stack_bytes
        && parts.with_ranges(kRanges).options().stack_bytes == options.stack_bytes
        && parts.with_ranges<4>().with_at_most(2).options().stack_bytes == options.stack_bytes;
}

void state_no_range() noexcept { static_cast<void>(spawn::waiting_parts(::fixy::concurrent::RangeCount{0})); }

}  // namespace

int main() {
    // The death case runs while the process has one thread.
    ::fixy::check::expect_dies(kTest, state_no_range, ::fixy::TextView{"ranges.raw() >= 1"});
    CRUCIBLE_TEST_ASSERT(kTest, keeps_the_options());
    CRUCIBLE_TEST_ASSERT(kTest, gives_each_shard_a_thread());
    CRUCIBLE_TEST_ASSERT(kTest, counts_the_grains_of_a_reduce());
    CRUCIBLE_TEST_ASSERT(kTest, counts_one_tag_for_a_reduce());
    CRUCIBLE_TEST_ASSERT(kTest, !asks_the_elements_of_a_reduce(2) && asks_the_elements_of_a_reduce(4));
    wait_through_an_input();
    CRUCIBLE_TEST_ASSERT(kTest, ends_a_wait_in_a_class_family());
    CRUCIBLE_TEST_ASSERT(kTest, waits::wait_through_the_segments(spawn::waiting_parts<2>()));
    run_the_shard_loops();
    CRUCIBLE_TEST_ASSERT(kTest, runs_the_grain_loop());
    CRUCIBLE_TEST_ASSERT(kTest, runs_the_cut_loop());
    ::fixy::check::pass(kTest, "test_sibling_waits_end: all tests passed\n");
    return 0;
}
