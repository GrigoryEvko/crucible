#pragma once

// The shared parts of the fixtures of the pool and of the parallel loops whose
// body stores a borrow of its own frame.  A body stores a Ref of its own local in
// a Cell of its caller, through a second name of the Cell.  The caller reads the
// Cell after the call, when the frame of the body ended.  Each fixture writes the
// store itself, because the plugin sees a store into a parameter of a helper.

#include <fixy/Core.h>
#include <fixy/OwnedRegion.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

namespace stored_borrow_rig {

namespace eff = ::foundation::effects;
namespace core = ::foundation::core;

// The object that a Ref names.  Two threads can write it, so no race rule refuses
// a cell that holds the Ref.
struct NumberBrand final {};
struct Number {
    using brand_type = NumberBrand;
    core::Atomic<int> value{7};
};
using Loan = core::Ref<Number const, NumberBrand>;
using Slot = core::Option<Loan>;
using Cell = core::Atomic<Slot>;

using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
using LoopCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using Worker = ::fixy::concurrent::PoolWorker<2, 0>;

// The tag of a region that the shards of a loop write.
struct Written {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

[[nodiscard]] inline ::fixy::concurrent::WorkerPlan<2> plan_of_two() noexcept {
    return ::fixy::concurrent::WorkerPlan<2>::flat(::fixy::concurrent::WorkerCount{2});
}

[[nodiscard]] inline ::fixy::HeapArray<float> make_items() noexcept {
    return ::fixy::mint_heap_array(eff::testing::test().alloc, ::fixy::HeapCount<float>::constant<64>(), 1.0F);
}

// An element of a loop that can keep a Ref.  Two threads can share the number,
// so no race rule refuses the element.
struct SharedNumber {
    using brand_type = NumberBrand;
    core::Atomic<int> value{7};
};
using Element = core::Option<core::Ref<SharedNumber const, NumberBrand>>;

[[nodiscard]] inline ::fixy::HeapArray<Element> make_empty_elements() noexcept {
    return ::fixy::mint_heap_array(eff::testing::test().alloc, ::fixy::HeapCount<Element>::constant<64>(),
                                   Element{core::none});
}

// The sum of the numbers that the elements name.  An empty element adds 0.
[[nodiscard]] inline int sum_numbers(::fixy::HeapArray<Element> const& elements) noexcept {
    int sum = 0;
    for (Element const& element : elements) {
        sum += element.match([](auto const& number) noexcept { return number->value.load_acquire(); },
                             []() noexcept { return 0; });
    }
    return sum;
}

// An element of an input that keeps a Ref behind a const door.  It states that two
// threads can share it, which its cell makes true.
class[[= ::foundation::transfer::synchronized{}]][[= ::foundation::transfer::sendable{}]] KeepsARef final {
    mutable core::Atomic<Element> kept_{Element{core::none}};

public:
    void keep(SharedNumber const& number) const noexcept { kept_.store_release(core::some(core::to(number))); }

    // The number that the kept Ref names, or 0 when the cell is empty.
    [[nodiscard]] int read() const noexcept {
        Element const kept = kept_.load_acquire();
        return kept.match([](auto const& number) noexcept { return number->value.load_acquire(); },
                          []() noexcept { return 0; });
    }
};

// The number that the Ref in the cell names, or 0 for an empty cell.
[[nodiscard]] inline int read_number(Cell const& cell) noexcept {
    Slot const kept = cell.load_acquire();
    return kept.match([](Loan const& number) noexcept { return number->value.load_acquire(); },
                      []() noexcept { return 0; });
}

// Runs body(worker, cell) in a pool of two workers, and then reads the cell.
// The cell stands inside the body of the pool, so the gate of run_worker_pool
// does not see it.
template <class Body>
[[nodiscard]] int read_after_pool(Body const& body) noexcept {
    return ::fixy::concurrent::run_worker_pool<2>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                  plan_of_two(),
                                                  [&body](Worker& caller) noexcept {
                                                      Cell cell{Slot{core::none}};
                                                      body(caller, cell);
                                                      return read_number(cell);
                                                  })
        .expect("the pool starts its workers");
}

}  // namespace stored_borrow_rig
