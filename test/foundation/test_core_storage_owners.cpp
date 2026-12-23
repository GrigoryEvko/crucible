// Each owner state of the base takes a block, shows it, and gives it back through the
// core of the owners.
//
// The test names no owner.  It walks the two homes of the owner states of foundation
// (test/foundation/owner_states.h), takes a block of the facts of each state from the
// storage door, and puts it into the state.  Then the state shows the block that it
// took, and OwnerBlocks gives it back as at the end of an owner.  A build with
// AddressSanitizer or ThreadSanitizer compares the bytes of each release with the bytes
// of its take, and it finds a block that no release gives back.  On the allocator of
// the base, the next take of the same facts gets the same slot, so the block went into
// the bin of the class that it came from.
//
// A state of a header that this unit does not include gets its proof from the walk
// units of test/layer, and no run here.

#include "owner_states.h"

#include <foundation/AlignedBytes.h>
#include <foundation/Platform.h>
#include <foundation/SwissTableBuffer.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Array.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Grow.h>
#include <foundation/core/Ref.h>
#include <foundation/core/SegmentList.h>
#include <foundation/core/SlotMap.h>
#include <foundation/core/SmallList.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace door = ::foundation::core::detail;
namespace test = ::crucible::test;

// The headers above declare each state that names no facts yet, so the count is exact
// here.  The check file of the door holds it as a limit.
constexpr std::meta::access_context kHere = std::meta::access_context::current();
static_assert(test::count_silent_states(std::meta::members_of(core::owner_state_home, kHere)) == test::kSilentStates,
              "kSilentStates of owner_states.h is the count of the states that name no facts");

// The states that the test runs, in the home of the owners that move and in the home of
// those that do not.
template <std::meta::info Home>
constexpr auto kStates = std::define_static_array(test::storage_states_of(std::meta::members_of(Home, kHere)));
static_assert(!kStates<core::owner_state_home>.empty() && !kStates<core::still_owner_state_home>.empty());

// Takes the storage of the facts for a count, which a constant layout ignores.
template <class Facts>
[[nodiscard]] door::HeldBlock<Facts> take_block(core::Alloc const& alloc, std::size_t count) noexcept {
    if constexpr (door::ConstantStorage<Facts>) {
        return door::HeldBlock<Facts>{door::take_storage_<Facts>(alloc)};
    } else {
        auto const slots = Facts::count::check(count).expect("the counts of the test are layouts");
        if constexpr (door::SharedStorage<Facts>) {
            return door::take_storage_<Facts>(alloc, slots);
        } else {
            return door::HeldBlock<Facts>{door::take_storage_<Facts>(alloc, slots), slots.elements()};
        }
    }
}

// True when the storage of the count comes from the bin of a class.
template <class Facts>
[[nodiscard]] constexpr bool is_slot(std::size_t count) noexcept {
    if constexpr (door::ConstantStorage<Facts>) {
        return ::foundation::alloc::class_for(Facts::layout).is_some();
    } else {
        return ::foundation::alloc::class_of_rounded_bytes(Facts::bytes_of(core::ElementCount{count})).is_some();
    }
}

// True when the two blocks start at one address.  The run-time take has the attribute
// malloc, so GCC folds a compare of its result with an earlier block to false.  This
// function reads the two blocks with no knowledge of the takes.
template <class Facts>
[[nodiscard, gnu::noipa]] bool has_one_start(door::HeldBlock<Facts> left, door::HeldBlock<Facts> right) noexcept {
    return left.first == right.first;
}

// One block through one state.  No element starts its life in the block, so a state
// whose release ends elements gives its block back with no end.
template <class State>
void pass_block_through(core::Alloc const& alloc, std::size_t count) noexcept {
    using Facts = typename State::facts;
    using Element = typename Facts::element;
    door::HeldBlock<Facts> const taken = take_block<Facts>(alloc, count);
    State const held = State::with_block(State{}, taken);
    CRUCIBLE_FATAL_INVARIANT(State::block_of(held) == taken);
    if constexpr (std::is_void_v<Element> || std::is_trivially_destructible_v<Element>) {
        door::OwnerBlocks::release(held);
    } else {
        door::OwnerBlocks::give_blocks(held);
    }
    if (!door::kIsHeapDoorInline || !is_slot<Facts>(count)) return;
    door::HeldBlock<Facts> const again = take_block<Facts>(alloc, count);
    CRUCIBLE_FATAL_INVARIANT(has_one_start<Facts>(again, taken));
    door::OwnerBlocks::give_blocks(State::with_block(State{}, again));
}

template <class State>
void pass_each_count(core::Alloc const& alloc) noexcept {
    if constexpr (door::ShowsOneBlock<State>) {
        if constexpr (door::ConstantStorage<typename State::facts>) {
            pass_block_through<State>(alloc, 1);
        } else {
            test::detail::for_each_sample_count(
                [&alloc](std::size_t count) noexcept { pass_block_through<State>(alloc, count); });
        }
    }
}

template <std::meta::info Home, std::size_t... Positions>
void pass_each_state(core::Alloc const& alloc, std::index_sequence<Positions...> /*positions*/) noexcept {
    (pass_each_count<typename[:kStates<Home>[Positions].type:]>(alloc), ...);
}
template <std::meta::info Home>
void pass_home(core::Alloc const& alloc) noexcept {
    pass_each_state<Home>(alloc, std::make_index_sequence<kStates<Home>.size()>{});
}

}  // namespace

int main() {
    core::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    pass_home<core::owner_state_home>(alloc);
    pass_home<core::still_owner_state_home>(alloc);
    return 0;
}
