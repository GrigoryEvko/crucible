#pragma once

// The doors of a test to the large blocks of the process (foundation/alloc/LargeBlocks.h).
//
//   LargeTesting::close_large_range(test)
//                                   closes the spaces of the large blocks of the
//                                   process, so each later take of more than
//                                   2 MiB asks the span source (the closed range)
//   LargeTesting::leave_range_start(test)
//                                   leaves the start of that range in the middle,
//                                   as a fork beside the first large take does
//   LargeTesting::take_back_range_start(test)
//                                   ends that state, so a take that waits for the
//                                   start makes the reservation
//   LargeTesting::with_open_purge(test, body)
//                                   calls body in the middle of a step of the purge
//                                   of the large blocks, whose granules are in the
//                                   call then
//   LargeTesting::take_large_on(test, node, bytes)
//                                   takes a large block as a thread on the node
//   LargeTesting::hold_space_turn(test, block, space), end_space_turn(test, block, space)
//                                   takes the turn of a space of the node of a
//                                   large block and keeps it, and ends such a turn
//
// Closed range
//   The heap door asks the span source for a block of more than 2 MiB and at most 1 GiB
//   only when the spaces of foundation/alloc/LargeBlocks.h give none, such as on a host
//   that refuses their reservation.  A test of that source behind the heap door closes
//   the spaces first.  The blocks of the spaces that live at the call still go back to
//   them.
//
// Each door takes the Test context of foundation/effects/Effect.h.  Only its testing door makes one, and the rule owners
// refuses that door in a unit that ships.  The doors stand apart from foundation/heap/RootTesting.h, because a test that
// closes the spaces needs no header of the heaps.
//
// This header is in the layer F1_rest of utils/rule-table.txt, above foundation/effects.

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/alloc/LargeBlocks.h>
#include <foundation/alloc/Purge.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Fork.h>

#include <cstddef>
#include <cstdint>

namespace foundation::heap {

class LargeTesting;

}  // namespace foundation::heap

namespace foundation::alloc::detail {

// The testing door of the private parts of the large blocks.  Its members are private, and LargeTesting is its one friend.
// A home owner row of utils/rule-table.txt keeps this definition in this header.
class LargeTestingDoor final : ::foundation::NoObject<LargeTestingDoor> {
    friend class ::foundation::heap::LargeTesting;

    // Closes the range of the large blocks of the process, as a refused reservation does.
    static void close_large_range_() noexcept { process_large_blocks.close_(); }

    // Leaves the mark of a thread that makes the reservation of the range now, as a fork in the middle of the
    // start does.  True when no thread made one before.
    [[nodiscard]] static bool leave_range_start_() noexcept {
        return process_large_blocks.state_
            .cas_acq_rel(LargeBlocks::kClosed, LargeBlocks::mark_of_(::foundation::os::current_fork_epoch()))
            .is_ok();
    }

    // Takes that mark back, so the next thread makes the reservation.  True when the mark stood there.
    [[nodiscard]] static bool take_back_range_start_() noexcept {
        return process_large_blocks.state_
            .cas_acq_rel(LargeBlocks::mark_of_(::foundation::os::current_fork_epoch()), LargeBlocks::kClosed)
            .is_ok();
    }

    // A step of the purge of the large blocks that stands still while body runs: its granules are in the call, and
    // their frames did not go back yet.  Gives the count of these granules.  The process of the test has no purger,
    // so the calling thread is the one that purges.
    template <class Body>
    [[nodiscard]] static std::size_t with_open_purge_(Body const& body) noexcept {
        PurgeCensus census{};
        std::size_t const granules = process_large_blocks.hold_step_();
        ::foundation::linear::call_lent(body);
        if (granules != 0) process_large_blocks.return_step_(census);
        return granules;
    }

    // A large block as a thread on the node takes it, so a host with one node has the cases of a thread that moves.  The
    // process has a large block already.
    [[nodiscard]] static AddressWord take_large_on_(std::uint32_t node, ::foundation::core::ByteCount bytes) noexcept {
        CRUCIBLE_PRE(process_large_blocks.is_open() && node < kNodesWithSpaces);
        return process_large_blocks.take_on_<NoOldRuns>(process_large_blocks.group_of_(node),
                                                        LargeBlocks::granules_of_(bytes), NoOldRuns{});
    }

    // Takes the turn of a space of the node of a large block and keeps it, as a thread that lost its CPU or a fork in
    // the middle of a turn does.  True when the turn was free.  The second function ends that turn.
    [[nodiscard]] static bool hold_space_turn_(AddressWord block, std::uint32_t space) noexcept {
        return space_beside_(block, space).try_take_turn(LargeBlocks::own_mark_());
    }
    static void end_space_turn_(AddressWord block, std::uint32_t space) noexcept {
        space_beside_(block, space).end_turn();
    }
    [[nodiscard]] static LargeSpace& space_beside_(AddressWord block, std::uint32_t space) noexcept {
        std::uint64_t const offset = static_cast<std::uint64_t>(block) - process_large_blocks.first_address_();
        std::uint64_t const own = offset / (kGranuleBytes * kSpaceGranules);
        return process_large_blocks.spaces_[own / kSpacesOfNode * kSpacesOfNode + space];
    }
};

}  // namespace foundation::alloc::detail

namespace foundation::heap {

class LargeTesting final : ::foundation::NoObject<LargeTesting> {
public:
    // Closes the range of the large blocks of the process (the closed range).  Complexity: O(1).
    static void close_large_range(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::LargeTestingDoor::close_large_range_();
    }

    // Leaves the start of the range of the large blocks in the middle, for a test of a fork.  True when no large
    // take came before.  Complexity: one arm and one compare-and-swap.
    [[nodiscard]] static bool leave_range_start(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        ::foundation::os::arm_fork_epoch().expect("the C library registers the fork handlers of the test");
        return ::foundation::alloc::detail::LargeTestingDoor::leave_range_start_();
    }

    // Takes back what leave_range_start left, so a waiting take makes the reservation.  True when the start still
    // stood in the middle.  Complexity: one compare-and-swap.
    [[nodiscard]] static bool take_back_range_start(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::LargeTestingDoor::take_back_range_start_();
    }

    // A large block as a thread on the node takes it, or the address 0.  The process has a large block already.
    // Complexity: the take of a space (foundation/alloc/LargeBlocks.h).
    [[nodiscard]] static ::foundation::alloc::AddressWord take_large_on(::foundation::effects::Test const& test,
                                                                        std::uint32_t node,
                                                                        ::foundation::core::ByteCount bytes) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::LargeTestingDoor::take_large_on_(node, bytes);
    }

    // Takes the turn of a space of the large blocks and keeps it, and ends such a turn.  The space is one of the
    // kSpacesOfNode spaces of the node of the block.  The first call is true when the turn was free.  Complexity: one
    // compare-and-swap.
    [[nodiscard]] static bool hold_space_turn(::foundation::effects::Test const& test,
                                              ::foundation::alloc::AddressWord block, std::uint32_t space) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::LargeTestingDoor::hold_space_turn_(block, space);
    }
    static void end_space_turn(::foundation::effects::Test const& test, ::foundation::alloc::AddressWord block,
                               std::uint32_t space) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::LargeTestingDoor::end_space_turn_(block, space);
    }

    // Calls body in the middle of a step of the purge of the large blocks, and gives the count of the granules in the
    // call of the step.  The process has no purger.  Complexity: the body and one step.
    template <class Body>
    [[nodiscard]] static std::size_t with_open_purge(::foundation::effects::Test const& test,
                                                     Body const& body) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::LargeTestingDoor::with_open_purge_(body);
    }
};

}  // namespace foundation::heap
