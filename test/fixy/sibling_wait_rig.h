#pragma once

// The shared parts of the fixtures whose loop body waits for a sibling, or whose
// waiting ranges are more than the grains of the loop (design note 4 of
// fixy/concurrent/Spawn.h).  Each fixture writes its loop and its body itself.
// test_sibling_waits_end runs such bodies on waiting parts, where each wait ends.

#include <fixy/Core.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/Platform.h>
#include <foundation/Sharded.h>
#include <foundation/core/Reduce.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "stored_borrow_rig.h"

namespace sibling_wait_rig {

namespace rig = stored_borrow_rig;
namespace core = ::foundation::core;
namespace spawn = ::fixy::spawn;

using Word = ::fixy::Atomic<int>;

[[nodiscard]] constexpr rig::PoolCtx grant_pool() noexcept { return rig::PoolCtx{rig::eff::testing::bg()}; }
// The parallelism rule runs independent parts of this budget on the calling thread, one
// after another.
inline constexpr ::fixy::concurrent::WorkBudget kBudget{.read_bytes = 64};
// The plan of the items of make_items() of stored_borrow_rig.h.
inline constexpr core::GrainPlan<1> kPlan{::fixy::ElementCount{64}};

// A class that holds the word that a body waits for.
struct Signals {
    Word started{0};
};
[[nodiscard]] inline ::fixy::HeapArray<Signals> make_signals() noexcept {
    return ::fixy::mint_heap_array_with<Signals>(rig::eff::testing::test().alloc,
                                                 ::fixy::HeapCount<Signals>::constant<64>(),
                                                 [](std::size_t) noexcept { return Signals{}; });
}

// An element of an input whose const door writes its word, as an element with a counter
// of its reads has.  Each part of a loop reads the one element.
struct Flag {
    mutable Word raised{0};
};

[[nodiscard]] inline ::fixy::HeapArray<Flag> make_flags() noexcept {
    return ::fixy::mint_heap_array_with<Flag>(rig::eff::testing::test().alloc, ::fixy::HeapCount<Flag>::constant<64>(),
                                              [](std::size_t) noexcept { return Flag{}; });
}

// An element that names a word of the caller.  No body can write the name, but each part
// reaches the word.
struct WordBrand final {};
struct NamedWord {
    using brand_type = WordBrand;
    Word raised{0};
};
struct Named {
    core::Ref<NamedWord, WordBrand> const word;
};
// An element that holds a word of its own and names one more word as const.
struct OwnWordAndName {
    core::Ref<NamedWord const, WordBrand> const peer;
    Word own{0};
};
// The same as an output of a loop of ranges, whose elements state that no second range
// writes what they name.
struct[[= ::foundation::transfer::sendable{}]] NamedOutput {
    core::Ref<NamedWord, WordBrand> const word;
};
template <class Element>
[[nodiscard]] ::fixy::HeapArray<Element> make_named(NamedWord& word) noexcept {
    return ::fixy::mint_heap_array_with<Element>(rig::eff::testing::test().alloc,
                                                 ::fixy::HeapCount<Element>::template constant<64>(),
                                                 [&word](std::size_t) noexcept { return Element{core::to(word)}; });
}

// A value of some segments with a counter of its reads.  A copy starts a counter of its own.
struct Counted {
    float value = 1.0F;
    mutable Word reads{0};

    Counted() = default;
    Counted(Counted const& other) noexcept : value{other.value} {}
    Counted& operator=(Counted const& other) noexcept {
        value = other.value;
        return *this;
    }
    ~Counted() = default;
};
[[nodiscard]] inline ::fixy::HeapArray<Counted> make_counted(std::size_t count) noexcept {
    return ::fixy::mint_heap_array_with<Counted>(rig::eff::testing::test().alloc,
                                                 ::fixy::HeapCount<Counted>::expect_fits(count, "the run fits"),
                                                 [](std::size_t) noexcept { return Counted{}; });
}

// True when a loop of cuts over four segments of eight counted elements ran on the parts.
// Each range waits at the first element for a second range.  Every part of the segments
// reads the whole run of the elements, so the ranges share that element.
template <class Parts>
[[nodiscard]] bool wait_through_the_segments(Parts const& parts) noexcept {
    ::fixy::HeapArray<Counted> const elements = make_counted(8);
    ::fixy::FixedArray<std::size_t, 5> const offsets{0, 2, 4, 6, 8};
    bool has_run = false;
    static_cast<void>(core::with_mut(make_counted(4), [&](auto out) noexcept {
        auto segments = core::mint_checked_segments(::fixy::View<Counted const>{elements.view()},
                                                    ::fixy::View<std::size_t const>{offsets.view()}, std::move(out))
                            .expect("the offsets fit the elements");
        has_run = spawn::for_each_cut(grant_pool(), parts, kBudget, core::GrainPlan<1>{::fixy::ElementCount{4}},
                                      spawn::cuts(std::move(segments)), spawn::windows(),
                                      [](auto part) noexcept {
                                          Word& reads = (*part.elements().begin()).reads;
                                          static_cast<void>(reads.fetch_add_acq_rel(1));
                                          while (reads.load_acquire() < 2) {
                                              CRUCIBLE_SPIN_PAUSE;
                                          }
                                      })
                      .is_ok();
    }));
    return has_run;
}

// The tag of Nondet, alone and inside an element.  With the tag, a body reads a tally and
// waits there for the adds of its siblings.
using Tag = ::foundation::effects::cap::Nondet;
using Tally = ::foundation::ShardedTally;
struct Tagged {
    float value = 1.0F;
    Tag tag;
    constexpr explicit Tagged(Tag given) noexcept : tag{given} {}
};
[[nodiscard]] inline Tag make_tag() noexcept { return rig::eff::testing::test().nondet; }
[[nodiscard]] inline ::fixy::HeapArray<Tagged> make_tagged(std::size_t count) noexcept {
    return ::fixy::mint_heap_array(rig::eff::testing::test().alloc,
                                   ::fixy::HeapCount<Tagged>::expect_fits(count, "the tagged run fits"),
                                   Tagged{make_tag()});
}
inline void add_and_wait(Tally const& tally, Tag const& tag, std::uint64_t expected) noexcept {
    tally.add(1);
    while (tally.read(tag) < expected) {
        CRUCIBLE_SPIN_PAUSE;
    }
}

// Part 0 waits for the word, which another part writes after it.
inline void wait_or_signal(bool is_first, Word& word) noexcept {
    if (is_first) {
        while (word.load_acquire() == 0) {
            CRUCIBLE_SPIN_PAUSE;
        }
    } else {
        word.store_release(1);
    }
}

}  // namespace sibling_wait_rig
