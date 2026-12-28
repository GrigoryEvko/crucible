// The bins of a heap beside a model of them (the ticks and the idle bins of large blocks of
// foundation/alloc/HeapState.h).
//
// The model holds one count of blocks for each class, and it knows these rules alone:
//   - A refill takes half a bin, and a flush gives half a bin, rounded down.  Each of the two is
//     a slow path of its class.
//   - Each whole count of kIdleBinPeriod slow paths is a turn.  When a class from kFirstIdleClass
//     on had a slow path in the period before and none in this one, each bin of these classes with
//     no slow path in this period goes home whole.  At a tick, that happens at each turn.
//   - At a tick, each idle bin of an earlier class keeps half of its blocks, rounded down.
//   - The slow path of a turn is a use in the new period.
//
// A Philox order of takes and releases runs in phases, so the classes come, go away and come back.
// After each call, the heap must have the slow paths and the bins of the model.  The same holds with
// flips of the purge, which make the heap slow, and with ends of tasks.  So no clock decides about a
// bin.

#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/Root.h>
#include <foundation/heap/RawHeap.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Philox.h>
#include <foundation/effects/Effect.h>

#include "test_purger.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using ::foundation::heap::RawHeap;

[[nodiscard]] TestRunnerCtx test_ctx() noexcept { return TestRunnerCtx{::foundation::effects::testing::test()}; }

using ClassKey = alloc::SizeClassKey;

class BinModel final {
public:
    void take(ClassKey key) noexcept {
        if (blocks_.at(key) == 0) {
            run_slow_path_(key);
            blocks_.set(key, half_of_(key));
        }
        blocks_.set(key, blocks_.at(key) - 1);
    }
    void release(ClassKey key) noexcept {
        if (blocks_.at(key) == capacity_of_(key)) {
            run_slow_path_(key);
            blocks_.set(key, capacity_of_(key) - half_of_(key));
        }
        blocks_.set(key, blocks_.at(key) + 1);
    }

    [[nodiscard]] std::uint64_t slow_paths() const noexcept { return slow_paths_; }
    [[nodiscard]] std::size_t blocks_of(ClassKey key) const noexcept { return blocks_.at(key); }
    // True when a turn or a tick took blocks out of the bin.
    [[nodiscard]] bool has_changed(ClassKey key) const noexcept { return changed_.at(key); }

private:
    [[nodiscard]] static std::size_t capacity_of_(ClassKey key) noexcept {
        return alloc::bin_capacity(alloc::SizeClass::of_key(key));
    }
    // The blocks of a refill and of a flush, rounded down.
    [[nodiscard]] static std::size_t half_of_(ClassKey key) noexcept { return capacity_of_(key) / 2; }
    [[nodiscard]] static bool goes_home_whole_(ClassKey key) noexcept {
        return key.raw() + 1 >= std::size_t{alloc::kFirstIdleClass};
    }

    void run_slow_path_(ClassKey active) noexcept {
        used_.set(active, true);
        ++slow_paths_;
        bool const is_tick = slow_paths_ % alloc::kHeapTickPeriod == 0;
        if (slow_paths_ % alloc::kIdleBinPeriod == 0) turn_(is_tick, active);
        if (is_tick) tick_(active);
    }
    void turn_(bool is_tick, ClassKey active) noexcept {
        bool gives_home = is_tick;
        for (ClassKey const key : core::IndexRange<alloc::kSizeClassCount>{})
            gives_home = gives_home || (goes_home_whole_(key) && used_before_.at(key) && !used_.at(key));
        for (ClassKey const key : core::IndexRange<alloc::kSizeClassCount>{}) {
            if (!goes_home_whole_(key)) continue;
            if (gives_home && !used_.at(key)) {
                if (blocks_.at(key) != 0) changed_.set(key, true);
                blocks_.set(key, 0);
            }
            used_before_.set(key, used_.at(key));
            used_.set(key, key == active);
        }
    }
    void tick_(ClassKey active) noexcept {
        for (ClassKey const key : core::IndexRange<alloc::kSizeClassCount>{}) {
            if (goes_home_whole_(key)) continue;
            if (!used_.at(key)) {
                if (blocks_.at(key) != 0) changed_.set(key, true);
                blocks_.set(key, blocks_.at(key) / 2);
            }
            used_.set(key, key == active);
        }
    }

    std::uint64_t slow_paths_ = 0;
    core::FixedArray<bool, alloc::kSizeClassCount> changed_{};
    core::FixedArray<std::size_t, alloc::kSizeClassCount> blocks_{};
    core::FixedArray<bool, alloc::kSizeClassCount> used_{};
    core::FixedArray<bool, alloc::kSizeClassCount> used_before_{};
};

// What happens beside the calls of a run.
enum class Beside : std::uint8_t {
    nothing,
    // The heap sees a flip after less than kBusyHeapPaths slow paths, so it is slow.
    flips,
    flips_and_ends_of_tasks,
};

constexpr std::size_t kCalls = 60000;
constexpr std::size_t kCallsOfPhase = 700;
constexpr std::size_t kMostHeld = 440;
constexpr std::uint64_t kOrderKey = 0x42494E53ULL;

struct HeldBlock final {
    alloc::AddressWord address{0};
    ClassKey key{core::StaticIndex<0>{}};
};

[[nodiscard]] std::uint32_t draw_of(std::size_t call, core::Index<4> word) noexcept {
    core::Philox4x32::Counter const words = core::Philox4x32::generate(std::uint64_t{call}, kOrderKey);
    return words.at(word);
}

// The class of a take.  A phase draws a share of its takes from at most four large classes.  In the
// first half of each kPhasesOfBorder phases, each tenth other take has a class at the border of the
// two rules.  In the second half, the three classes before the border stay idle over a whole tick.
constexpr std::size_t kPhasesOfBorder = 32;
[[nodiscard]] ClassKey class_of_call(std::size_t call) noexcept {
    constexpr std::uint32_t kFirstLarge = std::uint32_t{alloc::kFirstIdleClass} - 1;
    constexpr std::uint32_t kLarge = std::uint32_t{alloc::kSizeClassCount} - kFirstLarge;
    bool const has_border = call / kCallsOfPhase % kPhasesOfBorder < kPhasesOfBorder / 2;
    std::size_t const phase = kCalls + call / kCallsOfPhase;
    std::uint32_t const word = draw_of(call, core::index<1>());
    std::uint32_t const draw = draw_of(call, core::index<2>());
    if (word % 100 < draw_of(phase, core::index<0>()) % 5 * 8) {
        std::uint32_t const width = 1 + draw_of(phase, core::index<2>()) % 4;
        std::uint32_t const large = draw_of(phase, core::index<1>()) % kLarge + draw % width;
        return ClassKey::mask(kFirstLarge + core::min(large, kLarge - 1));
    }
    if (has_border && word / 100 % 10 == 0) return ClassKey::mask(kFirstLarge - 3 + draw % 6);
    return ClassKey::mask(draw % (kFirstLarge - 3));
}

void bins_follow_the_model(TestRunnerCtx const& test, Beside beside) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const ended = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [beside]() noexcept {
        TestRunnerCtx const inner = test_ctx();
        alloc::HeapState& heap = alloc::claim_thread_heap(::foundation::effects::testing::test().alloc);
        CRUCIBLE_TEST_ASSERT(inner, heap.ticks().word() == 0);
        BinModel model{};
        core::FixedList<HeldBlock, kMostHeld> held{};
        for (std::size_t call = 0; call < kCalls; ++call) {
            std::uint32_t const word = draw_of(call, core::index<0>());
            if (beside != Beside::nothing && word % 64 == 0) TestPurger::flip();
            if (beside == Beside::flips_and_ends_of_tasks && word % 16 == 1)
                static_cast<void>(alloc::flush_thread_outbox(::foundation::effects::testing::test().alloc));
            bool const is_release = held.size() == kMostHeld || (held.size() != 0 && word / 64 % 100 < 48);
            ClassKey key = class_of_call(call);
            if (is_release) {
                std::size_t const place = draw_of(call, core::index<3>()) % held.size();
                HeldBlock const block = *held.get(place).expect("a place below the size holds a block");
                HeldBlock const last = held.take_last().expect("the list holds a block");
                if (place != held.size())
                    held.set(core::Index<kMostHeld>::check(place).expect("a place of the list"), last);
                key = block.key;
                RawHeap::release(::foundation::effects::testing::test(), heap, alloc::SizeClass::of_key(key),
                                 block.address);
                model.release(key);
            } else {
                alloc::AddressWord const address =
                    RawHeap::allocate(::foundation::effects::testing::test(), heap, alloc::SizeClass::of_key(key));
                static_cast<void>(held.append(HeldBlock{.address = address, .key = key}).expect("the list has room"));
                model.take(key);
            }
            CRUCIBLE_TEST_ASSERT(inner, heap.ticks().word() == model.slow_paths());
            if (call % kCallsOfPhase == 0) CRUCIBLE_TEST_ASSERT(inner, heap.census().wrong_chunk_counts().raw() == 0);
            for (ClassKey const other : core::IndexRange<alloc::kSizeClassCount>{})
                CRUCIBLE_TEST_ASSERT(inner,
                                     heap.bin_blocks(alloc::SizeClass::of_key(other)).raw() == model.blocks_of(other));
        }
        // A tick took blocks out of the bin of each class before the border, and a turn or a tick did
        // so for each class after it.
        for (ClassKey const key : core::IndexRange<alloc::kSizeClassCount>{})
            CRUCIBLE_TEST_ASSERT(inner, key.raw() + 4 < std::size_t{alloc::kFirstIdleClass} || model.has_changed(key));
        for (HeldBlock const& block : held)
            RawHeap::release(::foundation::effects::testing::test(), heap, alloc::SizeClass::of_key(block.key),
                             block.address);
    });
    CRUCIBLE_TEST_ASSERT(test, ended.is_ok());
    pass(test, "  bins_follow_the_model: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test = test_ctx();
    bins_follow_the_model(test, Beside::nothing);
    bins_follow_the_model(test, Beside::flips);
    bins_follow_the_model(test, Beside::flips_and_ends_of_tasks);
    pass(test, "test_alloc_bin_turns: PASSED\n");
    return 0;
}
