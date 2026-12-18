#pragma once

// The testing door of the init of the root of the allocator of the base (the
// init after a fork of foundation/alloc/Root.h).
//
//   RootTesting::take_start(test)   arms the fork epoch and takes the start
//                                   of an empty root for the calling
//                                   process, with no init: true when the
//                                   root was empty
//   RootTesting::wipe_canary(test)  writes the wiped word into the canary of
//                                   a ready root, as a child of a fork with
//                                   no hook reads it
//
// Wiped canary
//   A child of a fork of the C library repairs at once, in the child hook of
//   the root.  A fork with no hook, such as a raw clone, leaves the repair to
//   the first slow path of the child.  The door gives a test the state of
//   such a child with no raw call: the next claim or slow path reads the
//   wiped word and runs the repair.  A test wipes the canary in a child
//   process, because the repair seals the heaps of the other threads.
//
// Taken start
//   A test of a fork during the init needs a root whose word reads starting
//   while no thread of the child runs the init.  The door moves the word
//   from empty to a start of the epoch of the process, as the start of the
//   root does, and writes nothing else.  The root then never reads ready in
//   that process, so a test takes the start in a child process.  The door
//   takes the Test context of foundation/effects/Effect.h.  Only its testing
//   door makes one, and the rule owners refuses that door in a unit that
//   ships.
//
// This header is in the layer F1_rest of utils/rule-table.txt, above
// foundation/effects.

#include <foundation/NoObject.h>
#include <foundation/alloc/Root.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Fork.h>

namespace foundation::heap {

class RootTesting;

}  // namespace foundation::heap

namespace foundation::alloc::detail {

// The testing door of the state word of the root.  Its member is private,
// and RootTesting is its one friend.  The invariant: the door of RootTesting
// takes the Test context, so no unit that ships takes a start with no init.
// A home owner row of utils/rule-table.txt keeps this definition in this
// header.
class RootTestingDoor final : ::foundation::NoObject<RootTestingDoor> {
    friend class ::foundation::heap::RootTesting;

    [[nodiscard]] static bool take_start_(::foundation::os::ForkEpoch epoch) noexcept {
        return alloc_root_.state_.cas_acq_rel(RootWord{}, RootWord::starting_in(epoch)).is_ok();
    }

    static void wipe_canary_() noexcept {
        CRUCIBLE_PRE(alloc_root_.is_ready());
        __builtin_bit_cast(::foundation::core::Atomic<CanaryWord>*, alloc_root_.canary_address_)
            ->store_release(CanaryWord::wiped);
    }
};

}  // namespace foundation::alloc::detail

namespace foundation::heap {

// The start of the root with no init, for the tests of a fork (the taken
// start).  The test context is the authority, and the door reads nothing of
// it.
class RootTesting final : ::foundation::NoObject<RootTesting> {
public:
    // Arms the fork epoch, then moves the word of an empty root to a start of
    // the epoch of the calling process.  True when the root was empty.
    // Complexity: one arm and one compare-and-swap.
    [[nodiscard]] static bool take_start(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::arm_fork_epoch_of_root_();
        return ::foundation::alloc::detail::RootTestingDoor::take_start_(::foundation::os::current_fork_epoch());
    }

    // Writes the wiped word into the canary of a ready root, as a child of a
    // fork with no hook reads it, so the next claim runs the repair (the
    // wiped canary).  Complexity: one store.
    static void wipe_canary(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::RootTestingDoor::wipe_canary_();
    }
};

}  // namespace foundation::heap
