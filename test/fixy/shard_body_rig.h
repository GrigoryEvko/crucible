#pragma once

// Bodies of the two loops of shards of fixy/concurrent/Spawn.h that keep a state from
// one call to the next.
//
// Each shard calls a body that no other shard wrote: a copy of its own, or one copy
// that no call writes (shares_its_copy_ of that header).  So each body here writes two
// for each call that its object saw into each element of its shard.  Two shards that
// share an object would write 2 and 4, and a shard with no call would leave its ones.
// The state lies in a capture, in a mutable member at a depth, behind an owner that the
// copy constructor makes again, or in a member that the body names through a Ref.  The
// last body keeps a Ref of a number, and it writes the number that it kept before that,
// which is none, so it writes 0.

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
using Items = ::fixy::HeapArray<float>;

[[nodiscard]] constexpr rig::PoolCtx grant_pool() noexcept { return rig::PoolCtx{rig::eff::testing::bg()}; }
inline constexpr std::size_t kShards = 4;

// Its bytes copy as bytes, and a const door writes them.  It states that two threads can
// share it, so the race rule admits it in a capture, and each shard has a copy.
struct[[= ::foundation::transfer::shareable{}]] StatedCalls {
    mutable int count = 0;

    [[nodiscard]] int add_one() const noexcept { return ++count; }
};
// The number whose Ref a body keeps.  It lives past each shard, and it is not 0.
inline constexpr rig::SharedNumber kKeptNumber{};
// A cell that keeps that Ref.
struct Keeper {
    mutable core::Atomic<rig::Element> kept{rig::Element{core::none}};
};

template <class Held>
[[nodiscard]] ::fixy::Box<Held> make_box() noexcept {
    return ::fixy::mint_box<Held>(rig::eff::testing::test().alloc);
}

// Writes two for each call into each element of a shard.
void write_calls(auto& shard, int calls) noexcept {
    for (float& element : shard)
        element = 2.0F * static_cast<float>(calls);
}

struct CountsInAMember {
    mutable int calls = 0;

    void operator()(auto shard, auto) const noexcept { write_calls(shard, ++calls); }
};

struct CountsInABox {
    ::fixy::Box<StatedCalls> calls = make_box<StatedCalls>();

    CountsInABox() = default;
    CountsInABox(CountsInABox const& /*other*/) noexcept {}
    CountsInABox& operator=(CountsInABox const&) = delete("a loop assigns no body");
    ~CountsInABox() = default;
    void operator()(auto shard, auto) const noexcept { write_calls(shard, calls->add_one()); }
};

// The Ref names an Atomic, on which a body can wait, so only waiting parts take it.  The
// constructor reads only the brand of its argument.
template <::foundation::brand::IsBrand Brand>
struct CountsInItself {
    Count calls{0};
    core::Ref<Count, Brand> own{core::erase_brand(core::to(calls))};

    explicit CountsInItself(core::Ref<Count, Brand> /*brand*/) noexcept {}
    CountsInItself(CountsInItself const& /*other*/) noexcept {}
    CountsInItself& operator=(CountsInItself const&) = delete("a loop assigns no body");
    ~CountsInItself() = default;
    void operator()(auto shard, auto) const noexcept { write_calls(shard, own->fetch_add_acq_rel(1) + 1); }
};

// A loop calls the one that a copy of the shard selects, which is not const.
struct HasTwoCalls {
    void operator()(auto shard, auto) noexcept { write_calls(shard, 1); }
    void operator()(auto shard, auto) const noexcept { write_calls(shard, 100); }
};

// A class with no name is no lambda, so its const call tells nothing of its second one.
inline constexpr struct {
    int calls = 0;

    void operator()(auto shard, auto) const noexcept { write_calls(shard, 100); }
    void operator()(auto shard, auto) noexcept { write_calls(shard, ++calls); }
} has_two_calls_and_no_name{};

struct TakesItsObject {
    int calls = 0;

    void operator()(this auto& self, auto shard, auto) noexcept {
        ++self.calls;
        write_calls(shard, self.calls);
    }
};

struct KeepsARefInABox {
    ::fixy::Box<Keeper> keeper = make_box<Keeper>();

    KeepsARefInABox() = default;
    KeepsARefInABox(KeepsARefInABox const& /*other*/) noexcept {}
    KeepsARefInABox& operator=(KeepsARefInABox const&) = delete("a loop assigns no body");
    ~KeepsARefInABox() = default;
    void operator()(auto shard, auto) const noexcept {
        rig::Element const before = keeper->kept.load_acquire();
        write_calls(shard, before.match([](auto const& number) noexcept { return number->value.load_acquire(); },
                                        []() noexcept { return 0; }));
        keeper->kept.store_release(core::some(core::to(kKeptNumber)));
    }
};

// The items after a loop of kShards shards of mint_parallel_for_n with the body.
[[nodiscard]] Items run_counted_loop(auto const& make_parts, cc::WorkBudget budget, auto const& body) noexcept {
    return ::fixy::with_region<rig::Written>(rig::make_items(), [budget, &make_parts, &body](auto region) noexcept {
        return spawn::mint_parallel_for_n(grant_pool(), make_parts(), budget, std::move(region),
                                          spawn::ShardCount{kShards}, spawn::reads(), body);
    });
}

// The same for mint_parallel_for.
[[nodiscard]] Items run_fixed_loop(auto const& make_parts, cc::WorkBudget budget, auto const& body) noexcept {
    return ::fixy::with_region<rig::Written>(rig::make_items(), [budget, &make_parts, &body](auto region) noexcept {
        return spawn::mint_parallel_for<kShards>(grant_pool(), make_parts(), budget, std::move(region), spawn::reads(),
                                                 body);
    });
}

inline void check_each_saw(Items const& items, int calls) noexcept {
    float const written = 2.0F * static_cast<float>(calls);
    for (float const item : items)
        CRUCIBLE_FATAL_INVARIANT(!(item < written) && !(item > written));
}

// The loop that a test runs.  The two loops on a host in one object would pass the size
// limit of an object.
enum class Loop : std::uint8_t {
    Counted,
    Fixed,
};

// Checks that each shard of the loop calls a body whose object saw one call.
template <Loop Tested>
void check_body(auto const& make_parts, cc::WorkBudget budget, auto const& body) noexcept {
    if constexpr (Tested == Loop::Counted) {
        check_each_saw(run_counted_loop(make_parts, budget, body), 1);
    } else {
        check_each_saw(run_fixed_loop(make_parts, budget, body), 1);
    }
}

template <Loop Tested>
void check_each_body(auto const& make_parts, cc::WorkBudget budget) noexcept {
    check_body<Tested>(make_parts, budget,
                       [calls = 0](auto shard, auto) mutable noexcept { write_calls(shard, ++calls); });
    check_body<Tested>(make_parts, budget, [calls = 0](this auto& /*self*/, auto shard, auto) noexcept -> void {
        write_calls(shard, ++calls);
    });
    check_body<Tested>(make_parts, budget,
                       [calls = StatedCalls{}](auto shard, auto) noexcept { write_calls(shard, calls.add_one()); });
    check_body<Tested>(make_parts, budget, CountsInAMember{});
    check_body<Tested>(make_parts, budget, CountsInABox{});
    check_body<Tested>(make_parts, budget, HasTwoCalls{});
    check_body<Tested>(make_parts, budget, has_two_calls_and_no_name);
    check_body<Tested>(make_parts, budget, TakesItsObject{});
    // The shards of one member share the copy of this body, which writes no state.
    check_body<Tested>(make_parts, budget, [table = ::fixy::FixedArray<int, 2>{1, 2}](auto shard, auto) noexcept {
        write_calls(shard, table.at(core::index<0>()));
    });
}

// A host and the split of mint_parallel_for refuse a body that can keep a Ref, so only
// the counted loop on waiting parts takes it.  The frame of the region takes no
// reference to such a body either, so the body starts its life inside that frame.
void check_a_body_that_keeps_a_ref(auto const& waiting_parts, cc::WorkBudget budget) noexcept {
    Items const items =
        ::fixy::with_region<rig::Written>(rig::make_items(), [budget, &waiting_parts](auto region) noexcept {
            return spawn::mint_parallel_for_n(grant_pool(), waiting_parts(), budget, std::move(region),
                                              spawn::ShardCount{kShards}, spawn::reads(), KeepsARefInABox{});
        });
    check_each_saw(items, 0);
}

}  // namespace shard_body_rig
