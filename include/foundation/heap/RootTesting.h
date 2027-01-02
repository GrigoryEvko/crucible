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
//   RootTesting::release_host_chunks(test, count)
//                                   puts count dirty chunks into the host
//                                   source, each a run of its own, for a test
//                                   of the purge of the host
//   RootTesting::with_host_source(test, body)
//                                   calls body with the host source of a ready
//                                   root, for the test doors of a chunk source
//                                   in fixy/os/ChunkSourceTesting.h
//   RootTesting::with_open_flip(test, stack, body)
//                                   takes the chain of a node stack of the span
//                                   source of the process as a flip does, calls
//                                   body between the two exchanges, and ends the
//                                   flip (the purge of foundation/alloc/Spans.h)
//   RootTesting::take_unwritten_span(test, request)
//                                   a span of the process whose bytes hold no
//                                   value.  mint_node_span writes zero over a
//                                   span that had an owner before, which takes a
//                                   page fault for each page.  This take writes
//                                   no byte, for a test that takes large spans
//                                   many times and reads none
//   RootTesting::close_large_range(test)
//                                   closes the spaces of the large blocks of the
//                                   process, so each later take of more than
//                                   2 MiB asks the span source (the closed range)
//   RootTesting::leave_range_start(test)
//                                   leaves the start of that range in the middle,
//                                   as a fork beside the first large take does
//   RootTesting::take_back_range_start(test)
//                                   ends that state, so a take that waits for the
//                                   start makes the reservation
//   RootTesting::with_open_purge(test, body)
//                                   calls body in the middle of a step of the purge
//                                   of the large blocks, whose granules are in the
//                                   call then
//   RootTesting::take_large_on(test, node, bytes)
//                                   takes a large block as a thread on the node
//   RootTesting::hold_space_turn(test, block, space), end_space_turn(test, block, space)
//                                   takes the turn of a space of the node of a
//                                   large block and keeps it, and ends such a turn
//   RootTesting::purge_with_no_root(test)
//                                   one step of the purge of the host in a
//                                   process with no ready root
//   RootTesting::fill_heap_table(test)
//                                   makes the heap table read full, and gives
//                                   the count of its claimed slots
//   RootTesting::restore_heap_table(test, count)
//                                   gives the table that count back
//   RootTesting::set_claimed_envelopes(test, count)
//                                   writes the count of the claimed envelopes of
//                                   the envelope table, and gives the count
//                                   before it
//
// Closed range
//   The heap door asks a slab or the span source for a large block only when the
//   spaces of foundation/alloc/LargeBlocks.h give none, such as on a host that refuses
//   their reservation.  A test of these two behind the heap door closes the spaces
//   first.  The blocks of the spaces that live at the call still go back to them.
//
// Full envelope table
//   The heaps of a test would have to hold two million envelopes, 1 GiB of them.
//   The door writes the count of the claims, and a remote free then finds no
//   fresh envelope.  It builds no envelope, and a claim reads only the count.  So
//   a test writes kEnvelopeCount or more, runs its frees, and gives the count
//   back before a heap needs a fresh envelope.
//
// Full heap table
//   A live thread holds each heap of a full table, and no test starts 65,532
//   threads.  The door writes the count of the table into the count of the
//   claimed slots, and a claim then finds no fresh slot.  It builds no slot, so
//   no reader of a slot can run while the table reads full: a test fills the
//   table on the one thread that then asks for a heap, and restores it before
//   it ends.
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

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/LargeBlocks.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/Spans.h>
#include <foundation/alloc/Window.h>
#include <foundation/core/Index.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Fork.h>
#include <foundation/os/NumaNode.h>

#include <cstdint>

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
        alloc_root_.canary_().store_release(LookWord{});
    }

    // The pairs of chunks of the host source, the first of each released
    // dirty onto node 0 (the dirty chunks of the host).
    static void release_host_chunks_(std::uint32_t count) noexcept {
        ensure_root();
        ChunkSource& source = *alloc_root_.host_source_.get();
        ChunkOwner const owner = claim_calling_heap_().self();
        ::foundation::os::NumaNodeId const node_zero{
            ::foundation::core::Index<::foundation::os::kMaxNumaNodes>{::foundation::core::StaticIndex<0>{}}};
        for (std::uint32_t index = 0; index < count; ++index) {
            OwnedChunk const released = start_host_chunk_(source, owner);
            static_cast<void>(start_host_chunk_(source, owner));
            source.release_chunk(released, node_zero).expect("a new chunk of the host holds no slab");
        }
    }

    // The chunk source of the host window of a ready root.
    [[nodiscard]] static ChunkSource& host_source_() noexcept {
        CRUCIBLE_PRE(alloc_root_.is_ready());
        return *alloc_root_.host_source_.get();
    }

    // Tells the heaps one flip of the host source, as the step of the purger does after
    // its flip (the look of foundation/alloc/Purge.h).  The process of the test has no purger,
    // so the calling thread is the one that counts the flip.
    static void tell_flip_() noexcept {
        ChunkPurgeWriter<RootTestingDoor> const writer{};
        static_cast<void>(host_source_().raise_asked_epoch(writer));
        std::uint32_t const told = host_source_().raise_told_epoch(writer);
        while (!try_tell_flip(alloc_root_.canary_(), told))
            CRUCIBLE_SPIN_PAUSE;
    }

    // The two doors of the purger to the boxes of the heaps.  The process of the test has no
    // purger, so the calling thread is the one that serves them.
    [[nodiscard]] static BoxService serve_boxes_() noexcept {
        CRUCIBLE_PRE(alloc_root_.is_ready());
        return HostChunkPurge::serve_boxes_();
    }
    static void close_boxes_() noexcept { HostChunkPurge::close_boxes_(); }

    // A flip of one stack of the span source of the process that stands still between
    // its two exchanges while body runs.  The process of the test has no purger, so the
    // calling thread is the one that flips.
    template <class Body>
    static void with_open_flip_(SpanStack stack, Body const& body) noexcept {
        SpanSource& source = process_span_source_();
        CRUCIBLE_FATAL_INVARIANT(source.try_start_aged_(stack.node));
        source.begin_flip_();
        SpanLink const chain = source.detach_chain_(source.nodes_[stack.node.raw()].heads[stack.span_class.raw()]);
        ::foundation::linear::call_lent(body);
        source.attach_chain_(source.aged_of_(stack.node).older[stack.span_class.raw()], chain);
        source.end_flip_();
    }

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

    // One step of the purge of the host while no root is ready, so the step
    // finds no source and purges nothing.  A step with a ready root would be
    // the step of a second purger, so the check holds in each build and under
    // each contract semantic (test/fixy/test_os_chunk_purger.cpp).
    [[nodiscard]] static PurgeStep purge_with_no_root_() noexcept {
        CRUCIBLE_FATAL_INVARIANT(!alloc_root_.is_ready());
        return HostChunkPurge::step_(FlipNews::heaps_too);
    }

    // Writes count into the count of the claimed slots of the heap table, and
    // gives the count before it (the full heap table).
    static std::uint32_t exchange_claimed_heaps_(std::uint32_t count) noexcept {
        CRUCIBLE_PRE(alloc_root_.is_ready() && count <= kHeapCount);
        return alloc_root_.claimed_heaps_.exchange_acq_rel(count);
    }

    // Writes count into the count of the claimed envelopes, and gives the count
    // before it (the full envelope table).
    [[nodiscard]] static std::uint32_t exchange_claimed_envelopes_(std::uint32_t count) noexcept {
        CRUCIBLE_PRE(alloc_root_.is_ready());
        return alloc_root_.claimed_envelopes_.exchange_acq_rel(count);
    }

    // A fresh chunk of the host source for the owner.
    [[nodiscard]] static OwnedChunk start_host_chunk_(ChunkSource& source, ChunkOwner owner) noexcept {
        return source.start_chunk(source.claim_chunk().expect("the host window holds a chunk for the test"), owner);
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
        ::foundation::os::arm_fork_epoch().expect("the C library registers the fork handlers of the test");
        return ::foundation::alloc::detail::RootTestingDoor::take_start_(::foundation::os::current_fork_epoch());
    }

    // Writes the wiped word into the canary of a ready root, as a child of a
    // fork with no hook reads it, so the next claim runs the repair (the
    // wiped canary).  Complexity: one store.
    static void wipe_canary(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::RootTestingDoor::wipe_canary_();
    }

    // Starts count pairs of fresh chunks of the host source for the heap of
    // the calling thread, and releases the first chunk of each pair dirty
    // onto node 0 (the dirty chunks of the host).  So the host holds count
    // more dirty chunks, each a run of its own, for a test of the steps of
    // the purge of the host.  No heap knows the second chunk of a pair, so it
    // stays owned for the life of the test process.  Complexity: 2 * count
    // starts of a chunk.
    static void release_host_chunks(::foundation::effects::Test const& test, std::uint32_t count) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::RootTestingDoor::release_host_chunks_(count);
    }

    // Calls body with the host source of a ready root.  A test of a heap refuses
    // the decommits of its window and reads the bytes of its chunks through the
    // test doors of a source, which take the source.  The body keeps no reference
    // to it.  Complexity: the body.
    template <class Body>
    static void with_host_source(::foundation::effects::Test const& test, Body const& body) noexcept {
        static_cast<void>(test);
        ::foundation::linear::call_lent(body, ::foundation::alloc::detail::RootTestingDoor::host_source_());
    }

    // A span of the span source of the process, as mint_node_span gives one, but with no value in its bytes
    // (SpanSource::take_unwritten).  The first call of the process starts the root.  Complexity: the take.
    [[nodiscard]] static ::foundation::core::Result<::foundation::alloc::UnwrittenSpan, ::foundation::alloc::AllocError>
    take_unwritten_span(::foundation::effects::Test const& test,
                        ::foundation::alloc::SpanRequest const& request) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::process_span_source_().take_unwritten(request);
    }

    // Tells the heaps that the host source flipped, for a test that flips the source with
    // a purger of its own.  Complexity: one compare-and-swap.
    static void tell_flip(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::RootTestingDoor::tell_flip_();
    }

    // Gives the pages of the boxes of some heaps back with one call, as a purger does between
    // two flips, and opens the chain of the boxes (foundation/alloc/RunBox.h).  Complexity: one call.
    [[nodiscard]] static ::foundation::alloc::BoxService serve_boxes(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RootTestingDoor::serve_boxes_();
    }

    // Closes the chain and leaves each box to its heap, as a purger does at its end.  Complexity:
    // linear in the boxes.
    static void close_boxes(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::RootTestingDoor::close_boxes_();
    }

    // Calls body in the middle of a flip of one node stack of the span source of the
    // process, whose chain is on no stack in that time.  After the call, the chain is on
    // the older stack.  That stack is empty at the call, and the process has no purger.
    // Complexity: the body and four exchanges.
    template <class Body>
    static void with_open_flip(::foundation::effects::Test const& test, ::foundation::alloc::SpanStack stack,
                               Body const& body) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::RootTestingDoor::with_open_flip_(stack, body);
    }

    // Closes the range of the large blocks of the process (the closed range).  Complexity: O(1).
    static void close_large_range(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::RootTestingDoor::close_large_range_();
    }

    // Leaves the start of the range of the large blocks in the middle, for a test of a fork.  True when no large
    // take came before.  Complexity: one arm and one compare-and-swap.
    [[nodiscard]] static bool leave_range_start(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        ::foundation::os::arm_fork_epoch().expect("the C library registers the fork handlers of the test");
        return ::foundation::alloc::detail::RootTestingDoor::leave_range_start_();
    }

    // Takes back what leave_range_start left, so a waiting take makes the reservation.  True when the start still
    // stood in the middle.  Complexity: one compare-and-swap.
    [[nodiscard]] static bool take_back_range_start(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RootTestingDoor::take_back_range_start_();
    }

    // A large block as a thread on the node takes it, or the address 0.  The process has a large block already.
    // Complexity: the take of a space (foundation/alloc/LargeBlocks.h).
    [[nodiscard]] static ::foundation::alloc::AddressWord take_large_on(::foundation::effects::Test const& test,
                                                                        std::uint32_t node,
                                                                        ::foundation::core::ByteCount bytes) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RootTestingDoor::take_large_on_(node, bytes);
    }

    // Takes the turn of a space of the large blocks and keeps it, and ends such a turn.  The space is one of the
    // kSpacesOfNode spaces of the node of the block.  The first call is true when the turn was free.  Complexity: one
    // compare-and-swap.
    [[nodiscard]] static bool hold_space_turn(::foundation::effects::Test const& test,
                                              ::foundation::alloc::AddressWord block, std::uint32_t space) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RootTestingDoor::hold_space_turn_(block, space);
    }
    static void end_space_turn(::foundation::effects::Test const& test, ::foundation::alloc::AddressWord block,
                               std::uint32_t space) noexcept {
        static_cast<void>(test);
        ::foundation::alloc::detail::RootTestingDoor::end_space_turn_(block, space);
    }

    // Calls body in the middle of a step of the purge of the large blocks, and gives the count of the granules in the
    // call of the step.  The process has no purger.  Complexity: the body and one step.
    template <class Body>
    [[nodiscard]] static std::size_t with_open_purge(::foundation::effects::Test const& test,
                                                     Body const& body) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RootTestingDoor::with_open_purge_(body);
    }

    // One step of the purge of the host in a process with no ready root.  The
    // purger of fixy/os/ChunkPurger.h lives in a Box, and the first block of
    // the allocator of the base makes the root, so a test takes the step of
    // such a process here.  A call with a ready root ends the process, so the
    // door never is a second purger.  The test calls it on its one thread, so
    // no other thread makes the root during the call.  Complexity: one load.
    [[nodiscard]] static ::foundation::alloc::PurgeStep
    purge_with_no_root(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RootTestingDoor::purge_with_no_root_();
    }

    // Makes the heap table of a ready root read full, and gives the count of
    // its claimed slots for restore_heap_table (the full heap table).
    // Complexity: one exchange.
    [[nodiscard]] static std::uint32_t fill_heap_table(::foundation::effects::Test const& test) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RootTestingDoor::exchange_claimed_heaps_(::foundation::alloc::kHeapCount);
    }

    // Gives the heap table the count of its claimed slots back (the full heap
    // table).  Complexity: one exchange.
    static void restore_heap_table(::foundation::effects::Test const& test, std::uint32_t count) noexcept {
        static_cast<void>(test);
        static_cast<void>(::foundation::alloc::detail::RootTestingDoor::exchange_claimed_heaps_(count));
    }

    // Writes the count of the claimed envelopes of a ready root, and gives the
    // count before it, which the test writes back (the full envelope table).
    // Complexity: one exchange.
    [[nodiscard]] static std::uint32_t set_claimed_envelopes(::foundation::effects::Test const& test,
                                                             std::uint32_t count) noexcept {
        static_cast<void>(test);
        return ::foundation::alloc::detail::RootTestingDoor::exchange_claimed_envelopes_(count);
    }
};

}  // namespace foundation::heap
