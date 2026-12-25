#pragma once

// Bodies of the two loops of shards of fixy/concurrent/Spawn.h that keep a state from
// one call to the next.
//
// Each shard calls a body that no other shard wrote: a copy of its own, or one copy
// that no call writes (shares_its_copy_ of that header).  So each body here adds the
// calls that its object saw to a sum, and the sum of a loop is the count of its shards.
// Two shards that share an object would add 1 and 2.  The state lies in a capture, in a
// mutable member at a depth, behind an owner that the copy constructor makes again, or
// in a member that the body names through a Ref.  The last body keeps a Ref of its own
// local, and it adds the number that it kept before that, which is 0.

#include <fixy/Core.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/Brand.h>
#include <foundation/Transfer.h>

#include <cstddef>
#include <cstdint>

#include "stored_borrow_rig.h"

namespace shard_body_rig {

namespace rig = stored_borrow_rig;
namespace core = ::foundation::core;
namespace cc = ::fixy::concurrent;
namespace spawn = ::fixy::spawn;
using Count = core::Atomic<int>;

inline constexpr rig::PoolCtx kCtx{rig::eff::testing::bg()};
inline constexpr std::size_t kShards = 4;

// A count that a const owner can change.
struct Calls {
    mutable Count count{0};

    [[nodiscard]] int add_one() const noexcept { return count.fetch_add_acq_rel(1) + 1; }
};
// Its bytes copy as bytes, and a const door writes them.  It states that two threads can
// share it, so the race rule admits it in a capture, and each shard has a copy.
struct[[= ::foundation::transfer::shareable{}]] StatedCalls {
    mutable int count = 0;

    [[nodiscard]] int add_one() const noexcept { return ++count; }
};
// A cell that keeps a Ref of the local of a body.
struct Keeper {
    mutable core::Atomic<rig::Element> kept{rig::Element{core::none}};
};

template <class Held>
[[nodiscard]] ::fixy::Box<Held> make_box() noexcept {
    return ::fixy::mint_box<Held>(rig::eff::testing::test().alloc);
}

template <::foundation::brand::IsBrand Brand>
struct CountsInAMember {
    core::Ref<Count, Brand> sum;
    mutable int calls = 0;

    explicit CountsInAMember(core::Ref<Count, Brand> total) noexcept : sum{total} {}
    void operator()(auto, auto) const noexcept { static_cast<void>(sum->fetch_add_acq_rel(++calls)); }
};

template <::foundation::brand::IsBrand Brand>
struct CountsInABox {
    core::Ref<Count, Brand> sum;
    ::fixy::Box<Calls> calls = make_box<Calls>();

    explicit CountsInABox(core::Ref<Count, Brand> total) noexcept : sum{total} {}
    CountsInABox(CountsInABox const& other) noexcept : sum{other.sum} {}
    CountsInABox& operator=(CountsInABox const&) = delete("a loop assigns no body");
    ~CountsInABox() = default;
    void operator()(auto, auto) const noexcept { static_cast<void>(sum->fetch_add_acq_rel(calls->add_one())); }
};

template <::foundation::brand::IsBrand Brand>
struct CountsInItself {
    core::Ref<Count, Brand> sum;
    Count calls{0};
    core::Ref<Count, Brand> own;

    explicit CountsInItself(core::Ref<Count, Brand> total) noexcept
        : sum{total}, own{core::erase_brand(core::to(calls))} {}
    CountsInItself(CountsInItself const& other) noexcept : sum{other.sum}, own{core::erase_brand(core::to(calls))} {}
    CountsInItself& operator=(CountsInItself const&) = delete("a loop assigns no body");
    ~CountsInItself() = default;
    void operator()(auto, auto) const noexcept {
        static_cast<void>(sum->fetch_add_acq_rel(own->fetch_add_acq_rel(1) + 1));
    }
};

// A loop calls the one that a copy of the shard selects, which is not const.
template <::foundation::brand::IsBrand Brand>
struct HasTwoCalls {
    core::Ref<Count, Brand> sum;

    void operator()(auto, auto) noexcept { static_cast<void>(sum->fetch_add_acq_rel(1)); }
    void operator()(auto, auto) const noexcept { static_cast<void>(sum->fetch_add_acq_rel(100)); }
};

template <::foundation::brand::IsBrand Brand>
struct TakesItsObject {
    core::Ref<Count, Brand> sum;
    int calls = 0;

    void operator()(this auto& self, auto, auto) noexcept {
        ++self.calls;
        static_cast<void>(self.sum->fetch_add_acq_rel(self.calls));
    }
};

template <::foundation::brand::IsBrand Brand>
struct KeepsARefInABox {
    core::Ref<Count, Brand> sum;
    ::fixy::Box<Keeper> keeper = make_box<Keeper>();

    explicit KeepsARefInABox(core::Ref<Count, Brand> total) noexcept : sum{total} {}
    KeepsARefInABox(KeepsARefInABox const& other) noexcept : sum{other.sum} {}
    KeepsARefInABox& operator=(KeepsARefInABox const&) = delete("a loop assigns no body");
    ~KeepsARefInABox() = default;
    void operator()(auto, auto) const noexcept {
        rig::Element const before = keeper->kept.load_acquire();
        static_cast<void>(sum->fetch_add_acq_rel(before.match(
            [](auto const& number) noexcept { return number->value.load_acquire(); }, []() noexcept { return 0; })));
        rig::SharedNumber const local{};
        keeper->kept.store_release(core::some(core::to(local)));
    }
};

// The sum of a loop of kShards shards of mint_parallel_for_n, with a body that adds to it.
[[nodiscard]] int sum_of_counted_loop(auto const& make_parts, cc::WorkBudget budget, auto const& make_body) noexcept {
    Count sum{0};
    auto const total = core::erase_brand(core::to(sum));
    static_cast<void>(::fixy::with_region<rig::Written>(
        rig::make_items(), [budget, total, &make_parts, &make_body](auto region) noexcept {
            return spawn::mint_parallel_for_n(kCtx, make_parts(), budget, std::move(region), spawn::ShardCount{kShards},
                                              spawn::reads(), make_body(total));
        }));
    return sum.load_acquire();
}

// The same for mint_parallel_for.
[[nodiscard]] int sum_of_fixed_loop(auto const& make_parts, cc::WorkBudget budget, auto const& make_body) noexcept {
    Count sum{0};
    auto const total = core::erase_brand(core::to(sum));
    static_cast<void>(::fixy::with_region<rig::Written>(
        rig::make_items(), [budget, total, &make_parts, &make_body](auto region) noexcept {
            return spawn::mint_parallel_for<kShards>(kCtx, make_parts(), budget, std::move(region), spawn::reads(),
                                                     make_body(total));
        }));
    return sum.load_acquire();
}

// The loop that a test runs.  The two loops on a host in one object would pass the size
// limit of an object.
enum class Loop : std::uint8_t {
    Counted,
    Fixed,
};

template <Loop Tested>
void check_each_body(auto const& make_parts, cc::WorkBudget budget) noexcept {
    auto const check = [&make_parts, budget](auto const& make_body) noexcept {
        if constexpr (Tested == Loop::Counted) {
            CRUCIBLE_FATAL_INVARIANT(sum_of_counted_loop(make_parts, budget, make_body) == int{kShards});
        } else {
            CRUCIBLE_FATAL_INVARIANT(sum_of_fixed_loop(make_parts, budget, make_body) == int{kShards});
        }
    };
    check([](auto sum) noexcept {
        return [sum, calls = 0](auto, auto) mutable noexcept { static_cast<void>(sum->fetch_add_acq_rel(++calls)); };
    });
    check([](auto sum) noexcept {
        return [sum, calls = 0](this auto& /*self*/, auto, auto) noexcept -> void {
            static_cast<void>(sum->fetch_add_acq_rel(++calls));
        };
    });
    check([](auto sum) noexcept {
        return [sum, calls = StatedCalls{}](auto, auto) noexcept {
            static_cast<void>(sum->fetch_add_acq_rel(calls.add_one()));
        };
    });
    check([](auto sum) noexcept { return CountsInAMember{sum}; });
    check([](auto sum) noexcept { return CountsInABox{sum}; });
    check([](auto sum) noexcept { return CountsInItself{sum}; });
    check([](auto sum) noexcept { return HasTwoCalls{sum}; });
    check([](auto sum) noexcept { return TakesItsObject{sum}; });
    // The shards of one member share the copy of this body, which writes no state.
    check([](auto sum) noexcept {
        return [sum, table = ::fixy::FixedArray<int, 2>{1, 2}](auto, auto) noexcept {
            static_cast<void>(sum->fetch_add_acq_rel(table.at(core::index<0>())));
        };
    });
}

// A host and the split of mint_parallel_for refuse a body that can keep a Ref, so only
// the counted loop on waiting parts takes it.
void check_a_body_that_keeps_a_ref(auto const& waiting_parts, cc::WorkBudget budget) noexcept {
    auto const make_body = [](auto sum) noexcept { return KeepsARefInABox{sum}; };
    CRUCIBLE_FATAL_INVARIANT(sum_of_counted_loop(waiting_parts, budget, make_body) == 0);
}

}  // namespace shard_body_rig
