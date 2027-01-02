#pragma once

// The huge spans of the allocator of the base: runs of 2 MiB units at the
// alignment of 2 MiB, each one mapping of its own outside the window, and a
// stack of free spans for each class on each NUMA node (the node stacks).
//
//   SpanClass                      the class of a span that the stacks hold:
//                                  2 MiB times 2^k for k of 0 to 9, so 2 MiB
//                                  to 1 GiB
//   span_class_of(units)           the class of a span of units units, a
//                                  NonZeroCount, or none past 1 GiB
//   SpanStack                      the node and the class of the stacks of a
//                                  span
//   SpanRequest                    the bytes of a span and its placement
//   SpanBuilt, SpanLink            the Built of the record of a span in the
//                                  registry of its source, and a link to one
//                                  (foundation/alloc/RecordTable.h)
//   StackHead                      the head of a node stack: a link to the
//                                  top record and a tag
//   SpanIdle, SpanLive             the states of a span record, which the
//                                  leases of foundation/alloc/RecordLease.h
//                                  hold (the lives of a span)
//   reserve_span_registry(records) a SpanRegistry of 1 to kMostSpanRecords
//                                  records, or the error of the kernel
//   SpanRegistry                   the reservation of the records of one
//                                  source, which only that reserve makes
//   SpanUnitTable                  the records of one source by the address of
//                                  their spans (the unit table)
//   SpanSource                     the registry of the records, the node
//                                  stacks and the counts of one source
//     source.take_unwritten(request)
//                                  an UnwrittenSpan of the request: a free
//                                  span of its class on its node, or a fresh
//                                  mapping.  The end of the span puts it back
//                                  onto the stack of its class on its node, or
//                                  unmaps it
//     source.take_unwritten_huge(request, written_now, block)
//                                  the same span, with huge pages for the units of
//                                  its first written_now bytes that hold no page yet
//     source.take(request)         the same span as a NodeSpan, whose bytes
//                                  read zero
//     source.record_at(first)      the proof of the record of the span that
//                                  starts at an address, or none
//     source.has_unit_table()      whether a first span reserved the table
//     source.counts()              the counts of the takes and the gives
//     source.purge_older(writer)   one bounded step of the purge of the spans that
//                                  are free since a time before the last flip
//     source.flip(writer)          the end of a period of the purge
//     source.held_on(node, class)  the spans on one stack, for a test
//     source.aged_on(node, class, stack)
//                                  the spans on one aged stack, for a test
//     source.kept()                the kept spans, for a test
//     source.stack_head(node, class), source.try_take_from(node, class, head)
//                                  the one step of a take from a stack, from
//                                  a head that the caller read (the testing
//                                  door of the tag)
//   UnwrittenSpan                  the owner of one span whose bytes hold no
//                                  value, so it has no view.  Its door zeroed()
//                                  gives the span as a NodeSpan
//   NodeSpan                       the owner of one span whose bytes read zero
//                                  at its start: the View of its bytes, the
//                                  units that a census measured huge
//                                  (huge_units), and the give at its end
//   mint_node_span(alloc, request) a NodeSpan of the span source of the
//                                  process, or the AllocError of the request
//   process_span_counts()          the counts of the span source of the
//                                  process
//
// Spans
//   A span holds whole units of 2 MiB (core::kHugePageBytes) at an address
//   that is a whole count of 2 MiB, so a huge page can map each unit.  A
//   request of b bytes takes the class of ceil(b / 2 MiB) units, rounded up
//   to a power of two.  A span of a class is one mapping of the bytes of the
//   class, and the request sees only its own bytes.  A span past 1 GiB, a
//   span of an interleaved placement, a span of a node past the
//   kNodeStackCount nodes with stacks, and a span of take_without_stack() are
//   one mapping of their own bytes, which the give unmaps (the kept spans tell
//   of a refused unmap).  A fresh
//   span is a reservation at the next place of a span, so the starts of the
//   spans that follow each other share no way tag of a first cache of AMD (the
//   places of spans of foundation/os/PageSource.h).  It is bound to its node, committed, and
//   advised MADV_NOHUGEPAGE: no fault of a client in the span compacts, and
//   khugepaged does not collapse it.  The kernel counts the bytes at the
//   commit (reserve_counted of the page door).  So a request of more bytes
//   than the memory and the swap of the host gives out_of_memory at the take,
//   except under vm.overcommit_memory=1, where the kernel refuses nothing.  The
//   count holds for one request.  Many spans that fit one by one can still
//   pass the memory of the host, as with the C library, and the kernel then
//   ends a process.
//   A broker thread, which may wait, books huge spans (book_span of
//   foundation/os/PageSource.h) and feeds them onto the huge stacks.
//   The heap door asks this source only past 1 GiB, and for a block that the
//   spaces of the process do not serve (foundation/alloc/LargeBlocks.h).
//
// Node stacks
//   Each node has one stack for each class.  A stack is a list of records,
//   linked through the link word of each record, and its head is one 64-bit
//   word: a tag of 32 bits and the index of the top record plus one.  A push
//   and a pop each move the head with one compare-and-swap, and each one
//   adds one to the tag.  So a pop that read a head, and lost the race to a
//   pop and a push of the same record, finds the tag changed and reads the
//   head again: the tag refuses the ABA step.  The tag wraps after 2^32 moves
//   of one stack between the read and the swap of one pop.  No lock guards a
//   stack, and no link lies in the memory of a span.
//
// Refusals
//   A take reads the stacks of its class on its node, and then it maps a fresh span.
//   The kernel can refuse that mapping while free spans of other classes and of other
//   nodes hold the address space or the committed memory.  Such spans collect when a
//   program changes its sizes, and when the host moves a thread to another node.  So a
//   refused mapping goes on in these steps:
//     1. The smallest free span that fits serves the request, from the stacks, the aged
//        stacks and the huge stacks of any node, and then from the kept spans.  A far span or a
//        longer one is better than a refusal.  Its give puts it back onto its own stack.  A
//        request with no stack looks at the kept spans alone
//     2. The take waits for its turn, and it searches the stacks after each sleep of the
//        wait.  Then it searches them and maps again, because the take before it can have
//        made the room, and another thread can have given a span that fits.  A request of
//        more bytes than the memory and the swap of the host gets out_of_memory before the
//        wait.  The kernel refuses such a commit under vm.overcommit_memory=0, whatever the
//        process unmaps
//     3. The take finds out whether an unmap of each free span can make the room.  It tries
//        a commit of the request less all free bytes (admits_commit of
//        foundation/os/PageSource.h).  The trial takes at most five system calls and touches
//        no page.  When the answer is no, no span leaves.  The answer is an estimate: a yes
//        does not promise that the request fits
//     4. The take unmaps one free span, a purged one first, and then the smallest.  Then it
//        searches the stacks and maps again, until a span or the mapping fits.  So no span
//        leaves after that
//   A take that gets no span gives the error of its last mapping.
//
//   Bound
//     One take unmaps at most as many spans as the source had records at its step 4.  So
//     it ends while other threads give spans without an end.
//
//   Turn
//     One take at a time does the steps 3 and 4.  A take holds the span that it unmaps, and
//     for a moment the map of its trial, and no other take can count them as free.  Without
//     the turn, another take would thus give an error beside enough memory.  The turn guards
//     no data: each step is safe with no turn.  So a take waits for it for at most
//     kRefusalTurnWait, and then it goes on without it.  A thread that loses its CPU while it
//     has the turn thus stops no other thread.  The wait is a spin for kRefusalTurnSpin, and
//     then sleeps of kRefusalTurnSleep.  The turn names the fork epoch of its process, so a
//     child of a fork takes a turn that a thread of its parent had, with no wait.
//
//     The heap door asks a second time after a refusal, for the reason
//     (foundation/alloc/AmbientBlock.h).  That request takes a free turn, but it waits for no
//     other take.  So one request of a caller waits at most kRefusalTurnWait in all.
//
//   Refused unmap
//     The kernel refuses the unmap of a span that lies inside one mapping, when the process
//     has its most mappings (the refused unmaps of foundation/os/PageSource.h).  The span
//     then goes back onto its stack with its entry of the unit table, and the take gives its
//     error.  A span with no stack becomes a kept span.
//
// Kept spans
//   The give of a span with no stack unmaps it.  When the kernel refuses that unmap at the
//   most mappings of the process, the source keeps the span as a free one.  Its pages go back
//   with a decommit, which needs no mapping more.  A kept span then costs address space and its
//   page tables.  With vm.overcommit_memory=2 its bytes also count as committed, because the
//   range stays writable.  When the kernel refuses the decommit too, the pages stay with the
//   span.
//     - A later take with no stack gets the smallest kept span that holds its bytes, and it
//       maps a fresh one only when none does.  So a program that takes and gives such a span
//       in turns keeps one range, also while the kernel refuses each unmap.
//     - A take of any class whose mapping the kernel refused gets such a span too, after each
//       free span of the stacks (the refusals).
//     - Each flip of the purge and each refused take tries the unmap of each kept span, and
//       each later unmap of a span with no stack tries at most kKeptTriesOfOneGive of them.  A
//       refusal says nothing about the next span: a span at the edge of its mapping needs no
//       mapping more, and its unmap makes its neighbor an edge.  A span whose unmap the kernel
//       refuses again gives its pages back, when the kernel refused them before.
//     - The kept spans stand on two stacks.  A try takes a span from the one stack, and a
//       refused span goes onto the other one at once.  When the first stack is empty, the two
//       change their parts.  So a try hides one span from the takes of other threads, and the
//       gives go through all kept spans in turns.
//   Spans of up to 32 MiB with no stack lie side by side, and the kernel joins them.  A longer
//   span has a gap beside it (the places of spans of foundation/os/PageSource.h), so its
//   unmap needs no mapping more.
//   A take looks for the smallest span with the whole chain in its hand.  A take of another
//   thread in that time finds no kept span, and it maps a fresh one.
//   A fork while another thread has a kept span in its hand leaves that span on no stack of
//   the child.  The span stays mapped there, and it stays in the count of the child.  So
//   kept() is too high in that child, and its takes and gives with no stack search in vain.
//
// Huge stacks and demand
//   Each node also has one huge stack for each class of 1 to 64 units: the
//   spans that a broker of huge pages booked, whose census measured their own
//   range and held each unit huge.  The record of a span keeps the units that
//   a census measured huge, so NodeSpan::huge_units() tells the taker the kind
//   of its pages, and the give puts a span back onto the huge stack only when
//   each unit is huge.  A take of such a class pops the huge stack first.  A
//   take that finds it empty raises the demand word of that stack by one, up
//   to the spans of kHugeDemandBytes, and wakes the broker through the wake
//   word of the source (foundation/os/WakeWord.h).  The broker reads the demand
//   words, books spans for them, and feeds each one onto its huge stack, which
//   lowers the demand by one.  This layer names no broker: SpanFeedDoor, whose
//   one definition is in fixy/concurrent/HugePageBroker.h, is the one door to
//   the demand words, the wake word and the feed.
//
// Huge pages of a take
//   A thread that writes a whole block one time pays one page fault for each 4 KiB of a
//   fresh span.  take_unwritten_huge() gives such a thread one fault for each unit of
//   2 MiB, where the node has a free huge page (take_huge_units of
//   foundation/os/PageSource.h).  The take writes each of these units, so the process holds
//   their memory from the take on.  For this reason the caller names the first bytes that it
//   writes right after the take, and the units past them get their pages at their first
//   write, as in each other span.  The take asks only for units that lie whole inside of
//   these bytes and past the old bytes.  So a span from a node stack keeps the pages that it
//   has, and a purged one gets huge pages again.
//   The fault of a unit can wait for a compaction, so the take asks for the tag Block.  No
//   advice stays on the span, so each later fault of it takes a page of the base size, and
//   its give is the give of each other span.  The record counts no unit as huge, because no
//   census looked.
//   The take is the plain take and one step after it, so a plain take pays nothing for it.
//   The step takes at most four calls that change the mapping, also on a host with no free
//   huge page.  Each of them waits for the mmap lock of the process.
//
// Bound
//   No byte cap bounds the stacks.  A free span of a class serves the next
//   request of its class on its node, so the free spans of a class on a node
//   are at most the peak of its live spans.  The purge gives the pages of a free
//   span back, and only a refused take unmaps one of a stack (the refusals).
//
// Purge
//   A free span keeps its pages on the node stack.  So a program that takes and gives
//   spans in turns meets no page fault.  The purge gives back the pages of each span
//   that no take needed for a whole period.  Each class has two more stacks on each
//   node, the older stack and the purged stack (the aged stacks).  Only the purge puts
//   a span there:
//     1. A flip ends each period.  It moves the chain of each node stack onto the older
//        stack of its class, which is empty then.  So each span of an older stack is free
//        since a time before the flip.
//     2. The steps of the next period take the spans from the older stacks.  One step gives
//        back at most kSpanPurgeBytesPerStep bytes of some spans in one call of the kernel, from
//        the end of a span on.  A span that keeps a part of its pages goes back onto its older
//        stack, so a take can get it between two steps.  A span with no page left goes onto the
//        purged stack.
//   So a span whose pages go back was free for one period or more, and the last page goes
//   in the period after that.  The caller of the purge states the period (the decay of
//   fixy/os/ChunkPurger.h).  With no purger, each free span keeps its pages.
//
//   Take
//     A take reads the node stack first, and a hit there reads no word of the purge.  A take
//     that misses reads the older stack, then the purged stack, and then it maps.  A purged
//     span costs no system call, and its pages fault in as those of a fresh one.  The record
//     counts the purged bytes, which lie at the end of the span and read zero.  So zeroed()
//     clears only the bytes before them.
//
//   Flip
//     A move takes the chain from one stack with one exchange, and puts it onto the other one
//     with a second exchange.  It writes no link, so its time does not depend on the count of
//     the spans.  Between the two exchanges the chain is on no stack.  A take that misses in
//     that time would map a fresh span beside free ones.  So a take whose node stack and older
//     stack are empty waits for the end of the flip, and then it reads both again.  It waits for
//     at most kSpanFlipWait, because the purger can lose its CPU in the middle.  Then it maps.
//
//     The first flip that moves a span maps the heads of the aged stacks.  When the kernel refuses
//     that map, the flip moves no span, and the next one tries again.
//
//   Refused decommit
//     The kernel can refuse to take pages, such as a range that a lock holds.  The span then
//     goes back onto its node stack, and it waits for the next two flips.
//
//   Purger
//     One thread at a time purges a source, which the SpanPurgeWriter of the caller proves.  So
//     only one thread puts a chain onto an older stack, and nothing can come there between the
//     two exchanges.  The purger holds the turn of the refused takes while it holds the spans of a
//     step, when the turn is free.  A refused take thus does not miss these spans.  When a refused
//     take has the turn, the step does not wait for it, and it holds one span only.  That take can
//     miss this one span, and it can then give a refusal although the span fits.
//
//     A take that nothing refused can miss them.  The purger holds the spans of one step, of
//     which kSpanPurgeBytesPerStep bytes at most go back, for one call of about 4 ms.  A take
//     that finds no other free span of its class in that time does not wait, and it maps a fresh
//     one.
//
//   Fork
//     The mark of a flip names the fork epoch of its process, so a take in a child waits for no
//     flip of its parent.  A fork in the middle of a flip or of a step leaves the chain or the
//     spans of the purger on no stack of the child.  The spans stay mapped there.
//
//   The huge stacks take no part, because the pages of their spans come from a broker.
//
// Zero and poison
//   The type of a span tells what its bytes hold.  A plain take gives an
//   UnwrittenSpan and writes no byte.  Its bytes can be those of the last owner,
//   so it has no view.  The caller of a plain take writes each byte that it
//   reads, so a clear would only write the block twice.
//
//   The span counts its old bytes: the bytes from its start that can hold data.
//   A fresh span has none, because the kernel gives zero pages.  In a span from
//   a stack, each byte of the request can be old, except the bytes that the
//   purge gave back.  zeroed() writes zero over the
//   old bytes alone, on the calling thread, so a zeroed take of a fresh span
//   touches no page.  A clear of two times the cache of level 3 or more goes past
//   the caches, and a smaller one through them (the rule of a clear of
//   foundation/os/StreamStart.h).
//
//   A span on a stack is poisoned for AddressSanitizer (foundation/os/Poison.h),
//   so a read through a View of a span after its end dies with a report.
//
// Registry
//   A source holds one record of 128 bytes for each span that it mapped: the
//   link, the stacks (the node and the class, or none), the first byte, the
//   mapped bytes, the purged bytes, the reservation of the span and its lease cell.  The
//   record table of the source builds each record, and each read goes
//   through the Built of a record, so the source casts no address.  A stack
//   holds links, so a pop gives the Built of a record with no check.  A
//   record lives for the life of its source, so a pop can read the link of
//   each record that a stack ever held.  A span that the give unmaps gives
//   its record to the stack of free records, and the next fresh span takes
//   it.  The registry of the process holds kProcessSpanRecords records in a
//   reservation of 32 MiB, which the table commits in steps of
//   kSpanRegistryStepBytes.  So the process holds at most 2^18 spans at a
//   time, at least 512 GiB of spans.
//
// Lives of a span
//   The lease cell of a record holds its generation and its state, idle or
//   live (SpanIdle and SpanLive).  One life is one owner: the take starts it
//   and parks the live lease in the record, and the give resumes the lease
//   and ends the life, which steps the generation.  A give of a record that
//   is not live ends the process at the resume.
//
// Unit table
//   An owner that keeps only the address and the count of its bytes, such as
//   an array, gives its block back with no record (heap_release_storage_ of
//   foundation/core/Heap.h).  The count tells the release that the block is a
//   span, and the unit table names the record.  A span starts at a whole
//   count of 2 MiB, so the unit of its first byte belongs to it alone.  The
//   entry of that unit holds the word of the record.  A give by an address
//   ends the process when the entry is empty, when the record holds another
//   first byte, and when the span holds fewer bytes than the release names.
//
//   A source reserves its table for reads and writes at its first span, so a
//   process with no block past 2 MiB pays no address space for it.  The kernel
//   puts the table below that span, so the first two spans of a source stand
//   the bytes of the table further apart than each later pair.  Each page
//   of the table commits at its first write, and one page of 4 KiB covers
//   2 GiB of address space.  The table is advised MADV_NOHUGEPAGE, so one
//   entry commits no huge page.  Two threads that map the first spans at the
//   same time each reserve a table, one swap decides, and the other thread
//   gives its reservation back.  So no thread waits for another one, and a
//   fork in the middle leaves no child that waits.  When the kernel gives no
//   address space for the table, the take gives its mapping back and returns
//   the error span_table_refused, and a later take asks for the table again.
//   The door that ends the process at a refused allocation then names the
//   table and its bytes in its text (src/foundation/os/Heap.cpp).
//
//   The entry of a span is written before the span leaves the source for the
//   first time, and it is empty before the range is unmapped.  One function
//   holds that order: SpanSource::end_range_ takes the record, empties its entry,
//   and then unmaps its range.  A take from a stack and a give onto a stack write
//   no entry, because the record keeps its range.  So:
//     - The thread that releases a block got the block from the thread that
//       took it, and the write of the entry happens before that.  The read
//       of the entry thus finds it with no order of its own.  The write
//       still has release order and the read has acquire order: a release of
//       an address that its caller does not own then reads a whole record.
//     - The kernel can give an unmapped range to the next mapping of another
//       thread at once.  The unmap and the map take the lock of the address
//       space of the process, so the empty entry comes before the write of the
//       next span of the range.  The writer reads the old entry with the
//       same exchange, and an entry that is not empty ends the process.
//
//   A child of a fork reads its own copy of the table.  Each span that the
//   child can own has its entry, because the entry comes before the span
//   leaves the source.  A thread that the fork left out can leave a mapped
//   range with an empty entry, or an entry of a span that no owner holds.
//   The range stays mapped in the child, so no later span takes it.  So the
//   fork handlers read no entry and write none.  The purge of the chunks
//   reads none either: a chunk lies in the window, and no span does.
//
// Threads
//   Each thread takes and gives spans of each source.  A stack and the free
//   records are lock-free, and each count is a tally or an atomic word on
//   the one line of the counts.  The fields of a record other than its link
//   have one writer: the thread that popped the record, or the thread that
//   took it fresh, until its push.  The push publishes them with release,
//   and the pop that wins takes them with acquire.
//
// This header is in the layer F0_doors of utils/rule-table.txt, beside the
// window door.  src/foundation/alloc/Spans.cpp holds the bodies.

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/RecordLease.h>
#include <foundation/alloc/RecordTable.h>
#include <foundation/alloc/TakeRefusal.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/HandoffSlot.h>
#include <foundation/core/Index.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/List.h>
#include <foundation/core/NonZeroCount.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/WakeWord.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The classes of the node stacks: 2 MiB times 2^k, for k of 0 to 9.
inline constexpr std::size_t kSpanClassCount = 10;
using SpanClass = ::foundation::core::Index<kSpanClassCount>;

// The nodes with stacks of their own: the nodes 0 to 63.  A span of a node
// past them is a mapping of its own.
inline constexpr std::size_t kNodeStackCount = 64;

// The position of the stacks of a node in a source: the number of a node
// below kNodeStackCount.
using NodeStackIndex = ::foundation::core::Index<kNodeStackCount>;

// The position of the stacks of a node, or none for a node past them.
[[nodiscard]] constexpr ::foundation::core::Option<NodeStackIndex>
node_stack_of(::foundation::os::NumaNodeId node) noexcept {
    return NodeStackIndex::check(node.raw());
}

// The bytes of the largest class: 1 GiB.
inline constexpr std::size_t kLargestClassedSpanBytes = ::foundation::core::kHugePageBytes.raw()
                                                     << (kSpanClassCount - 1);

// The classes of the huge stacks: the classes of 1 to 64 units, which a
// booking of foundation/os/PageSource.h can make (kMaxSpanUnits).
inline constexpr std::size_t kHugeSpanClassCount = 7;
using HugeSpanClass = ::foundation::core::Index<kHugeSpanClassCount>;

// The huge class of a class, or none for a class past 64 units.
[[nodiscard]] constexpr ::foundation::core::Option<HugeSpanClass> huge_class_of(SpanClass span_class) noexcept {
    return HugeSpanClass::check(span_class.raw());
}

// The bytes of huge spans that the demand of one node asks for, at most, in
// each huge class (the demand).
inline constexpr std::size_t kHugeDemandBytes = std::size_t{64} << 20;

// The most demand of one huge class on one node: the spans of the class in
// kHugeDemandBytes, and at least one.
[[nodiscard]] constexpr std::uint32_t huge_demand_cap(HugeSpanClass huge_class) noexcept {
    std::size_t const spans = kHugeDemandBytes / (::foundation::core::kHugePageBytes.raw() << huge_class.raw());
    return spans == 0 ? 1U : ::foundation::core::wrapping_narrow<std::uint32_t>(spans);
}

// The class whose span holds units units: the power of two at or above
// units, or none past 1 GiB.  Complexity: O(1).
[[nodiscard]] constexpr ::foundation::core::Option<SpanClass>
span_class_of(::foundation::core::NonZeroCount units) noexcept {
    std::size_t const count = units.raw();
    // The width of a count above zero lies in 1 to 64.
    std::size_t const width =
        count == 1 ? 0 : ::foundation::core::wrapping_narrow<std::size_t>(::foundation::core::bit_width(count - 1));
    return SpanClass::check(width);
}

// The bytes of a span of the class.
[[nodiscard]] constexpr ::foundation::core::ByteCount span_class_bytes(SpanClass span_class) noexcept {
    return ::foundation::core::ByteCount{::foundation::core::kHugePageBytes.raw() << span_class.raw()};
}

// The stacks of a span of a class on a node with stacks (the node stacks):
// the position of the stacks of its node, and its class.  A span with no
// stack is a mapping of its own, which the give unmaps.
struct SpanStack final {
    NodeStackIndex node{::foundation::core::StaticIndex<0>{}};
    SpanClass span_class{::foundation::core::StaticIndex<0>{}};
};

// The bytes of a span and its placement.  The bytes are above zero.
struct SpanRequest final {
    ::foundation::core::ByteCount bytes{std::size_t{0}};
    ::foundation::os::Placement placement{};
};

// The records of the registry of the process (the registry).
inline constexpr std::size_t kProcessSpanRecords = std::size_t{1} << 18;

// The longest wait of a refused take for its turn (the refusals): 500 ms.  The take that has the
// turn unmaps written spans, and the unmap of one of 1 GiB, the largest class, took about 200 ms on
// the development host.  A take that goes on earlier can give an error just before the room comes,
// and a late span is better than an error.
inline constexpr ::foundation::os::Nanoseconds kRefusalTurnWait{std::uint64_t{500} * 1000 * 1000};

// The spin at the start of that wait, and the length of each sleep after it.  A take that has the
// turn for a short time ends inside the spin.  Past the spin, a waiting take leaves its CPU to the
// take that unmaps, because a host with no memory often has more threads than CPUs.
inline constexpr ::foundation::os::Nanoseconds kRefusalTurnSpin{std::uint64_t{50} * 1000};
inline constexpr ::foundation::os::Nanoseconds kRefusalTurnSleep{std::uint64_t{100} * 1000};

// The most bytes that one step of the purge gives back (the purge): 32 MiB, as for a step of the chunks.
// A step makes one call of the kernel, which took about 4.4 ms for them on the development host, and a
// purger with other work waits that long for a step.
inline constexpr ::foundation::core::ByteCount kSpanPurgeBytesPerStep{std::size_t{32} << 20};

// The longest wait of a take for the end of a flip (the purge): 200 us.  A flip took less than 30 us
// on the development host, for each count of spans.  Only a purger that loses its CPU takes longer.
inline constexpr ::foundation::os::Nanoseconds kSpanFlipWait{std::uint64_t{200} * 1000};

// The most kept spans whose unmap one give tries again (the kept spans).  Beside 1,000 kept spans
// whose unmap the kernel refuses, a give took 8.1 us at p50 on the development host, and 5.1 us with
// a stop at the first refusal.
inline constexpr std::size_t kKeptTriesOfOneGive = 4;

// The two stacks of the kept spans (the kept spans).
enum class KeptStack : std::uint8_t {
    first,
    second,
};
inline constexpr std::size_t kKeptStackCount = 2;

// The two stacks of a class on a node that only the purge fills (the purge).
enum class AgedStack : std::uint8_t {
    // The spans that are free since a time before the last flip.
    older,
    // The spans with no page.
    purged,
};
inline constexpr std::size_t kAgedStackCount = 2;

class SpanRecord;
class SpanVoucher;

// The states of a span record (the lives of a span), which the leases of
// foundation/alloc/RecordLease.h hold.  A record starts idle: no owner
// holds its span.  One life of a record is one owner.  A take starts a life
// from idle to live, and the owner, a NodeSpan, keeps the record by its
// word, so the live lease waits parked in the record.  The give resumes the
// lease and ends the life, which steps the generation, and the record goes
// back to idle, on a stack or on the stack of free records.  So a proof of
// the record names an ended life after the give.  A NodeSpan crosses
// threads, and its live state with it.
struct SpanIdle final {};
struct[[= ::foundation::transfer::sendable{}]] SpanLive final {};

// The tag of the record table of a registry, and the tokens of its records:
// the Built of a record, a link to one, and the head of a node stack, a link
// with a tag (foundation/alloc/Records.h, the node stacks).  The voucher of
// the tag turns the word of the record of a NodeSpan back into its Built.
// The tag names the two states of a record and their two edges.
struct SpanRegistryTag final {
    using voucher = SpanVoucher;
    using states = StateList<SpanIdle, SpanLive>;
    using edges = EdgeList<Edge<SpanIdle, SpanLive>, Edge<SpanLive, SpanIdle>>;
};
using SpanBuilt = Built<SpanRecord, SpanRegistryTag>;
using SpanChecked = CheckedBuilt<SpanRecord, SpanRegistryTag>;
using SpanLink = RecordLink<SpanRecord, SpanRegistryTag>;
using StackHead = TaggedLink<SpanRecord, SpanRegistryTag>;

// Where the span of a take came from.
enum class SpanOrigin : std::uint8_t {
    // A fresh mapping, whose bytes read zero.
    fresh,
    // A stack, so each byte can be one of the owner before.
    stack,
};

// The counts of one source.  Each count of a take or a give is a tally
// (foundation/core/Atomic.h), which orders no other data.  The count of
// feeds rises with release, so a thread that reads a new feed with acquire
// finds the fed span on its stack.  counts() reads each one with acquire.
struct SpanCounts final {
    // Fresh mappings, takes from a stack, gives onto a stack, and unmaps.
    std::uint64_t fresh_maps = 0;
    std::uint64_t stack_takes = 0;
    std::uint64_t stack_gives = 0;
    std::uint64_t unmaps = 0;
    // The records of the registry that the bump built: at most the records
    // of the registry, also after many refused takes.
    std::uint64_t built_records = 0;
    // Takes from a huge stack, takes of a huge class that found the huge
    // stack empty, and booked spans that a broker fed onto a huge stack.
    std::uint64_t huge_takes = 0;
    std::uint64_t huge_misses = 0;
    std::uint64_t feeds = 0;
};

// The record of one span (the registry): two cache lines.  Only the source
// reads and writes a field.  The lease cell is the one field that a caller
// reaches in place, and only the edges of the leases write it (the lives of
// a span).
class alignas(64) SpanRecord final {
public:
    constexpr SpanRecord() noexcept = default;
    SpanRecord(SpanRecord const&) = delete("a record lives at its place in the registry: the stacks link it there");
    SpanRecord& operator=(SpanRecord const&) = delete("a record lives at its place in the registry");

    // The state word of the record, for LeasedRecord of
    // foundation/alloc/RecordLease.h.  A reader asks it is_in<State>().
    [[nodiscard]] LeaseCell<SpanRegistryTag>& state() noexcept { return lease_; }
    [[nodiscard]] LeaseCell<SpanRegistryTag> const& state() const noexcept { return lease_; }

    // The count of the ended lives of the record, with acquire order (the
    // generations of foundation/alloc/Records.h).  A life ends when the
    // source takes the span back from its owner.
    [[nodiscard]] LiveGeneration live_generation() const noexcept { return lease_.live_generation(); }

private:
    friend class SpanSource;

    // The next record of its stack, or none.  A pop reads it while another
    // thread can push the record, so it is atomic.
    ::foundation::core::Atomic<SpanLink> link_{};
    // The stacks of the span, or none for a mapping of its own.
    ::foundation::core::Option<SpanStack> stack_{};
    // The first byte and the mapped bytes of the span, and its reservation.  Only
    // SpanSource::end_range_ ends the reservation (the unit table).
    std::uintptr_t first_ = 0;
    ::foundation::core::ByteCount mapped_bytes_{std::size_t{0}};
    ::foundation::core::Option<::foundation::os::Reservation> reservation_{};
    // The bytes at the end of the span whose pages the purge gave back.  It is zero
    // for a span that is on no aged stack (the purge).
    ::foundation::core::ByteCount purged_bytes_{std::size_t{0}};
    // The units of the span that a census measured huge (huge stacks and
    // demand).  A fresh mapping, advised MADV_NOHUGEPAGE, holds none.
    ::foundation::os::SpanUnitSet huge_units_{};
    // The generation and the state of the record in one word (the lives of a
    // span).  The edges of its leases write it, and a check on another
    // thread reads its generation.
    LeaseCell<SpanRegistryTag> lease_{};
    std::uint8_t spare_[128 - sizeof(::foundation::core::Atomic<SpanLink>)
                        - sizeof(::foundation::core::Option<SpanStack>) - sizeof(std::uintptr_t)
                        - 2 * sizeof(::foundation::core::ByteCount)
                        - sizeof(::foundation::core::Option<::foundation::os::Reservation>)
                        - sizeof(::foundation::os::SpanUnitSet) - sizeof(LeaseCell<SpanRegistryTag>)]{};
};

// The bytes of one record.
inline constexpr std::size_t kSpanRecordBytes = 128;

// The step of a commit of a registry: 512 records.
inline constexpr std::size_t kSpanRegistryStepBytes = std::size_t{64} << 10;

// The most records of a registry: a link holds the index of a record plus
// one in 32 bits.
inline constexpr std::size_t kMostSpanRecords = 0xFFFFFFFEULL;

// The records of a registry of the bytes: one for each kSpanRecordBytes, and
// at most kMostSpanRecords.  A reserve rounds its bytes up to a whole page,
// so a registry of the most records can hold more bytes than they need, and
// no record lies in the bytes past the last one.  Complexity: O(1).
[[nodiscard]] constexpr ::foundation::core::ElementCount
span_registry_records(::foundation::core::ByteCount bytes) noexcept {
    std::size_t const records = bytes.raw() / kSpanRecordBytes;
    return ::foundation::core::ElementCount{records < kMostSpanRecords ? records : kMostSpanRecords};
}

namespace detail {

// The one builder of a SpanRegistry: the body of reserve_span_registry.  The
// source file of the spans defines it.
struct SpanRegistryDoor;

}  // namespace detail

// The registry of a source (the registry): one reservation, which the
// record table of the source commits in steps as it builds records.  It
// holds 1 to kMostSpanRecords records.  Only reserve_span_registry makes
// one, so no source holds a reservation of another size, or of another
// use.  It moves and does not copy.
class SpanRegistry final {
public:
    SpanRegistry(SpanRegistry&&) noexcept = default;
    SpanRegistry& operator=(SpanRegistry&&) noexcept = default;
    SpanRegistry(SpanRegistry const&) =
        delete("a registry owns its reservation alone: a copy would unmap it two times");
    SpanRegistry&
    operator=(SpanRegistry const&) = delete("a registry owns its reservation alone: a copy would unmap it two times");
    ~SpanRegistry() = default;

    // The count of the records of the registry (span_registry_records).
    [[nodiscard]] ::foundation::core::ElementCount records() const noexcept {
        return span_registry_records(reservation_.size());
    }

private:
    friend class SpanSource;
    friend struct detail::SpanRegistryDoor;

    explicit SpanRegistry(::foundation::os::Reservation&& reservation) noexcept
        : reservation_{static_cast<::foundation::os::Reservation&&>(reservation)} {}

    ::foundation::os::Reservation reservation_;
};

// The registry of a source of records records, or the error of the kernel.
// The count is 1 to kMostSpanRecords.  Complexity: one call of the kernel.
[[nodiscard]] ::foundation::core::Result<SpanRegistry, ::foundation::os::Errno>
reserve_span_registry(::foundation::core::ElementCount records) noexcept;

namespace detail {

// The one builder of an UnwrittenSpan and of a NodeSpan: the take of a source
// gives it the fields of the span.  The source defines it.
struct NodeSpanDoor;

}  // namespace detail

class SpanSource;

// The bits of an address that the kernel gives to a mapping with no hint of
// an address: 47 on x86-64 and 48 on aarch64.  A host with five levels of page
// tables, or with addresses of 52 bits, gives a larger address only to a
// mapping that asks for one, and no door of the base asks.
#if defined(__aarch64__)
inline constexpr std::size_t kUserAddressBits = 48;
#else
inline constexpr std::size_t kUserAddressBits = 47;
#endif

// The units of 2 MiB of that address space, and the place of the unit of an
// address in the unit table.
inline constexpr std::size_t kAddressUnitShift = 21;
inline constexpr std::size_t kAddressUnitCount = std::size_t{1} << (kUserAddressBits - kAddressUnitShift);
using AddressUnit = ::foundation::core::Index<kAddressUnitCount>;

// The bytes of a unit table: 256 MiB on x86-64, and 512 MiB on aarch64.
inline constexpr std::size_t kSpanUnitTableBytes =
    kAddressUnitCount * sizeof(::foundation::core::Atomic<std::uint32_t>);

// The role of the one thread that puts the reservation into its table, and the role
// of the purger, which puts the reservation of the aged stacks into its source.
struct SpanTableReserve final {};
struct SpanAgedReserve final {};

// The table that names the record of a span from its address (the unit
// table).  Each entry is a word of 4 bytes for one unit of 2 MiB of address
// space: the index of the record plus one, as the state of a NodeSpan holds
// it, or zero for no record.  So the pages of the table hold plain words, and
// only the voucher of the registry tag turns a word back into a Built.  A
// source holds one table, and only the source reaches it.
class SpanUnitTable final {
public:
    constexpr SpanUnitTable() noexcept = default;
    SpanUnitTable(SpanUnitTable const&) = delete("a table owns its reservation alone");
    SpanUnitTable& operator=(SpanUnitTable const&) = delete("a table owns its reservation alone");
    SpanUnitTable(SpanUnitTable&&) = delete("a table holds an atomic word, which other threads reach at its address");
    SpanUnitTable& operator=(SpanUnitTable&&) = delete("a table owns one reservation for its life");
    ~SpanUnitTable() = default;

    // True after the first span of the source.  One acquire load.
    [[nodiscard]] bool is_reserved() const noexcept { return first_.load_acquire() != 0; }

private:
    friend class SpanSource;

    // Reserves the table when it has no reservation yet, or gives
    // span_table_refused when the kernel gives no address space for it.
    // Complexity: O(1), one acquire load, and the calls of the reserve for the
    // first span.
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, AllocError> reserve_() noexcept;

    // Names the record in the entry of the unit of the first byte of its
    // span.  The table is reserved and the entry is empty, or the process
    // ends.  Complexity: O(1), one exchange.
    void enter_(AddressWord first, SpanBuilt record) noexcept;

    // Empties the entry of the unit of the first byte of the span of the
    // record.  The entry names the record, or the process ends.  Complexity:
    // O(1), one exchange.
    void clear_(AddressWord first, SpanBuilt record) noexcept;

    // The record of the entry of the unit of the address, or none for an
    // empty entry, for a source with no span yet, and for an address outside
    // the units.  Complexity: O(1), two acquire loads.
    [[nodiscard]] ::foundation::core::Option<SpanBuilt> record_at_(AddressWord address) const noexcept;

    // The address of the first entry, or zero before the reserve.
    ::foundation::core::Atomic<std::uint64_t> first_{0U};
    // The reservation, which the thread whose swap set first_ puts here.
    // Only the end of the table reads it, so no thread takes it out.
    ::foundation::core::HandoffSlot<::foundation::os::Reservation, SpanUnitTable, SpanTableReserve> reservation_{};
};

}  // namespace foundation::alloc

namespace foundation::core::detail::owner {

// The fields of a span: its source, its record, its first byte and the bytes
// of its request, or none and zeros when it holds no span.
struct NodeSpanState {
    using owner_state_mark = OwnerStateMark;
    using facts = NoHeapStorage;
    static constexpr bool runs_element_code = false;

    ::foundation::alloc::SpanSource* source = nullptr;
    std::uint8_t* first = nullptr;
    std::size_t bytes = 0;
    // The index of the record of the span plus one, or zero in an emptied
    // state.  The state is trivially copyable, so it holds the word of a link,
    // which only the door of the source turns back into a Built.
    std::uint32_t record = 0;

    [[nodiscard]] static constexpr NodeSpanState emptied(NodeSpanState const& /*state*/) noexcept {
        return NodeSpanState{};
    }

    // Gives the span back to its source (the node stacks).
    static void release(NodeSpanState const& state) noexcept;
};

// The fields of a span whose bytes hold no value: the fields of its span, and the
// count of the bytes of the request from the first one on that can hold the data of
// an owner before.
struct UnwrittenSpanState {
    using owner_state_mark = OwnerStateMark;
    using facts = NoHeapStorage;
    static constexpr bool runs_element_code = false;

    NodeSpanState span{};
    std::size_t old_bytes = 0;

    [[nodiscard]] static constexpr UnwrittenSpanState emptied(UnwrittenSpanState const& /*state*/) noexcept {
        return UnwrittenSpanState{};
    }

    // Gives the span back to its source (the node stacks).
    static void release(UnwrittenSpanState const& state) noexcept { NodeSpanState::release(state.span); }
};

}  // namespace foundation::core::detail::owner

namespace foundation::alloc {

// The owner of one span (the spans).  The core of foundation/core/Owner.h
// gives the moves and the end, and the end gives the span back to its
// source.  The span holds the bytes of its request, each one zero at its
// start (zero and poison).
// sendable{}: a move-only owner of a span that the give of a source takes from each thread (the node stacks).
class [[nodiscard]][[= ::foundation::transfer::sendable{}]] NodeSpan final
    : public ::foundation::core::OwnerCore<::foundation::core::detail::owner::NodeSpanState, NodeSpan> {
    using State = ::foundation::core::detail::owner::NodeSpanState;
    using Core = ::foundation::core::OwnerCore<State, NodeSpan>;

public:
    NodeSpan(NodeSpan const&) = delete("a NodeSpan owns its span alone: a copy would give it back two times");
    NodeSpan&
    operator=(NodeSpan const&) = delete("a NodeSpan owns its span alone: a copy would give it back two times");
    NodeSpan(NodeSpan&&) noexcept = default;
    NodeSpan& operator=(NodeSpan&&) noexcept = default;
    ~NodeSpan() = default;

    // The count of the bytes of the request.
    [[nodiscard]] ::foundation::core::ByteCount size() const noexcept {
        return ::foundation::core::ByteCount{state_.bytes};
    }

    // The first byte, as a number that holds no borrow.  It is a whole count
    // of 2 MiB.
    [[nodiscard]] std::uintptr_t address() const noexcept { return __builtin_bit_cast(std::uintptr_t, state_.first); }

    // The proof of the record of the span with the generation of the record
    // at the call (the generations of foundation/alloc/Records.h).  The span
    // holds a record.  Complexity: O(1), one acquire load.
    [[nodiscard]] SpanChecked checked() const noexcept;

    // The units of the span that a census measured huge, as the record of the
    // span holds them: none for a fresh mapping, and each unit for a span that
    // a broker booked and fed (the census of a span).  The span holds a record.
    // Complexity: O(1).
    [[nodiscard]] ::foundation::os::SpanUnitSet huge_units() const noexcept;

    // The View of the bytes of the request.  It borrows this span.
    [[nodiscard]] ::foundation::core::View<std::uint8_t> view() & noexcept {
        return ::foundation::core::View<std::uint8_t>{run_key_(), state_.first, state_.bytes};
    }
    [[nodiscard]] ::foundation::core::View<std::uint8_t const> view() const& noexcept {
        return ::foundation::core::View<std::uint8_t const>{run_key_(), state_.first, state_.bytes};
    }
    void view() && = delete("a view of a temporary NodeSpan points into a span that the full expression gives back");
    void
    view() const&& = delete("a view of a temporary NodeSpan points into a span that the full expression gives back");

private:
    friend struct detail::NodeSpanDoor;

    NodeSpan(SpanSource* source, std::uint8_t* first, std::size_t bytes, SpanBuilt record) noexcept
        : Core{State{source, first, bytes, record.index().raw() + 1}} {}
};

// The owner of one span whose bytes hold no value (zero and poison).  It has no view
// and no read, so no code reads a byte of an owner before.  The core of
// foundation/core/Owner.h gives the moves and the end, and the end gives the span back
// to its source.
// sendable{}: a move-only owner of a span that the give of a source takes from each thread (the node stacks).
class [[nodiscard]][[= ::foundation::transfer::sendable{}]] UnwrittenSpan final
    : public ::foundation::core::OwnerCore<::foundation::core::detail::owner::UnwrittenSpanState, UnwrittenSpan> {
    using State = ::foundation::core::detail::owner::UnwrittenSpanState;
    using Core = ::foundation::core::OwnerCore<State, UnwrittenSpan>;

public:
    UnwrittenSpan(UnwrittenSpan const&) =
        delete("an UnwrittenSpan owns its span alone: a copy would give it back two times");
    UnwrittenSpan& operator=(UnwrittenSpan const&) =
        delete("an UnwrittenSpan owns its span alone: a copy would give it back two times");
    UnwrittenSpan(UnwrittenSpan&&) noexcept = default;
    UnwrittenSpan& operator=(UnwrittenSpan&&) noexcept = default;
    ~UnwrittenSpan() = default;

    // The count of the bytes of the request.
    [[nodiscard]] ::foundation::core::ByteCount size() const noexcept {
        return ::foundation::core::ByteCount{state_.span.bytes};
    }

    // The count of the old bytes: the bytes of the request from the first one on that
    // can hold the data of an owner before.  Each byte past them reads zero.
    [[nodiscard]] ::foundation::core::ByteCount old_bytes() const noexcept {
        return ::foundation::core::ByteCount{state_.old_bytes};
    }

    // The first byte, as a number that holds no borrow.  It is a whole count
    // of 2 MiB.
    [[nodiscard]] std::uintptr_t address() const noexcept {
        return __builtin_bit_cast(std::uintptr_t, state_.span.first);
    }

    // Writes zero over the old bytes, and gives the span with a zero in each byte.
    // Complexity: linear in the old bytes, so O(1) for a fresh span.
    [[nodiscard]] NodeSpan zeroed() && noexcept;
    void zeroed() & = delete("zeroed gives the span away as a NodeSpan: call it on std::move(span)");

    void view() const = delete("the bytes of an UnwrittenSpan hold no value: take a NodeSpan from zeroed()");

private:
    friend struct detail::NodeSpanDoor;

    UnwrittenSpan(SpanSource* source, std::uint8_t* first, std::size_t bytes, SpanBuilt record,
                  std::size_t old_bytes) noexcept
        : Core{State{::foundation::core::detail::owner::NodeSpanState{source, first, bytes, record.index().raw() + 1},
                     old_bytes}} {}
};

// The voucher of the registry tag (the vouchers of foundation/alloc/Records.h).
// The state of a NodeSpan holds the word of its record, which a NodeSpan took
// from a Built, and the door of the source turns the word back into the Built
// at the end of the span.  An entry of the unit table holds such a word too,
// which the table took from a Built, and the table turns it back.
class SpanVoucher final : ::foundation::NoObject<SpanVoucher> {
    friend struct detail::NodeSpanDoor;
    friend class SpanUnitTable;

    [[nodiscard]] static constexpr SpanBuilt built_of_word_(std::uint32_t word) noexcept { return SpanBuilt{word - 1}; }
};

}  // namespace foundation::alloc

// The one definition of the door of the span source to the reservation of a
// span (foundation/os/PageSource.h).  Its members are private, and its one friend
// is the span source.  The feed of the source moves the reservation of an admitted
// span into a record, and a fresh map commits its span whole.  No object of the
// class exists.
class foundation::os::BookedSpanDoor final : ::foundation::NoObject<BookedSpanDoor> {
    friend class ::foundation::alloc::SpanSource;

    // The commit of the whole range of a fresh span (commit_whole_ of Reservation).
    [[nodiscard]] static ::foundation::core::Result<CommittedRange, Errno>
    commit_whole_(Reservation& reservation) noexcept {
        return reservation.commit_whole_();
    }

    // The reservation of the span, which the span gives up.
    [[nodiscard]] static Reservation take_reservation_(BookedSpan&& span) noexcept {
        return static_cast<Reservation&&>(span.reservation_);
    }
};

namespace foundation::alloc {

// The door of a broker of huge pages to a source (the demand): the demand
// words, the wake word and the feed of a booked span.  This layer names no
// type of fixy, so the class has no definition here.  Its one definition is in
// fixy/concurrent/HugePageBroker.h, and an owner row of the rule home in
// utils/rule-table.txt names that header as its one home.
class SpanFeedDoor;

// The registry, the node stacks and the counts of one source (the node
// stacks).  A source holds atomic words that other threads reach at their
// address, so it does not move.
class SpanSource final {
public:
    // A source over a registry that the caller reserved
    // (reserve_span_registry), whose records the type bounds.
    explicit SpanSource(SpanRegistry&& registry) noexcept;

    SpanSource(SpanSource const&) = delete("a source holds the one registry of its spans");
    SpanSource& operator=(SpanSource const&) = delete("a source holds the one registry of its spans");
    SpanSource(SpanSource&&) = delete("a source holds atomic words, which other threads reach at their address");
    SpanSource& operator=(SpanSource&&) = delete("a source holds one registry for its life");
    ~SpanSource() = default;

    // A span of the request (the spans): a free span of its class on its
    // node, or a fresh mapping, or what the free spans can do for a refused
    // mapping (the refusals).  The bytes of the request are above zero.
    // Bytes past kMaxBlockBytes give layout_too_large with no call, a
    // registry with no free record gives out_of_memory, and a reserve or a
    // commit that the kernel refuses gives out_of_memory.  A refused reserve
    // of the unit table gives span_table_refused.  The take writes no byte of
    // the span.  Complexity: one pop of a stack, or the calls of a fresh
    // mapping.  A refused mapping waits at most kRefusalTurnWait, and it unmaps
    // at most each free span.  Each step of a take from a node stack stands in place.
    [[nodiscard, gnu::flatten]] ::foundation::core::Result<UnwrittenSpan, AllocError>
    take_unwritten(SpanRequest const& request) noexcept;

    // A fresh span on the node of take_unwritten(), which its give unmaps (the spans).  It is for a caller whose later
    // requests go to another source, because no one would take its pages from a stack.  Complexity: one mapping.
    [[nodiscard]] ::foundation::core::Result<UnwrittenSpan, AllocError>
    take_without_stack(SpanRequest const& request) noexcept;

    // The span of take_unwritten() for a thread that writes its first written_now bytes right
    // after the take and that can wait (the huge pages of a take).  Complexity: the take, and
    // take_huge_units of foundation/os/PageSource.h for the units of these bytes with no page.
    [[nodiscard]] ::foundation::core::Result<UnwrittenSpan, AllocError>
    take_unwritten_huge(SpanRequest const& request, ::foundation::core::ByteCount written_now,
                        ::foundation::core::Block block) noexcept;

    // The span of take_unwritten() with a zero in each byte.  Complexity: the take,
    // and one write over the old bytes.
    [[nodiscard]] ::foundation::core::Result<NodeSpan, AllocError> take(SpanRequest request) noexcept;

    // The counts of the source, each one read with acquire.
    [[nodiscard]] SpanCounts counts() const noexcept;

    // True when the record of the proof still holds the life of the proof:
    // no give took its span back since the proof (the generations of
    // foundation/alloc/Records.h).  Complexity: O(1), one acquire load.
    [[nodiscard]] bool is_live(SpanChecked checked) const noexcept;

    // The proof of the record of the span whose first byte is first, with the
    // generation of the record at the call, or none when no span of the
    // source starts there (the unit table).  A span on a stack keeps its
    // range until a refused take unmaps it, and a kept span until the kernel
    // takes its unmap, so its address still names its record there.
    // Complexity: O(1), three acquire loads.
    [[nodiscard]] ::foundation::core::Option<SpanChecked> record_at(AddressWord first) const noexcept;

    // True after the first span of the source, which reserves the unit table.
    // One acquire load.
    [[nodiscard]] bool has_unit_table() const noexcept { return units_.is_reserved(); }

    // The count of the records of the stack of the class on the node, by a
    // walk of its links.  Only a test calls it, when no other thread takes or
    // gives a span of the stack.  Complexity: linear in the records of the
    // stack.
    [[nodiscard]] ::foundation::core::ElementCount held_on(NodeStackIndex node, SpanClass span_class) const noexcept;

    // The same count for one aged stack of the class on the node (the purge).
    [[nodiscard]] ::foundation::core::ElementCount aged_on(NodeStackIndex node, SpanClass span_class,
                                                           AgedStack stack) const noexcept;

    // The same count for the kept spans.
    [[nodiscard]] ::foundation::core::ElementCount kept() const noexcept;

    // One step of the purge (the purge): it gives back the pages of the spans of the
    // older stacks, at most kSpanPurgeBytesPerStep bytes.  Its progress is carried when
    // an older stack still holds a span at the end, and else flipped: the caller can end
    // the period with flip().  The writer proves the one purger of the source.
    // Complexity: O(kNodeStackCount * kSpanClassCount) reads, and one call of the kernel.  A
    // process with no call for many ranges takes one call for each span of the step, and so
    // does each span after one that the kernel refuses (decommit_each of
    // foundation/os/PageSource.h).
    template <class Owner>
    [[nodiscard]] PurgeStep purge_older(SpanPurgeWriter<Owner> const& /*writer*/) noexcept {
        return purge_older_();
    }

    // The end of a period of the purge (the purge): the spans of each node stack move onto
    // their older stack.  Each older stack is empty at the call: the last step of
    // purge_older() gave flipped, or the process ends.  Complexity:
    // O(kNodeStackCount * kSpanClassCount), and two exchanges for each stack that holds a
    // span.
    template <class Owner>
    void flip(SpanPurgeWriter<Owner> const& /*writer*/) noexcept {
        flip_();
    }

    // The head of the stack of the class on the node, read with acquire (the
    // testing door of the tag).
    [[nodiscard]] StackHead stack_head(NodeStackIndex node, SpanClass span_class) const noexcept;

    // One step of a take from the stack of the class on the node, from a
    // head that the caller read: the span of the top record of that head, or
    // none when the head names no record or the stack moved since the read.
    // The span holds the bytes of the request, which fit its class.
    [[nodiscard]] ::foundation::core::Option<NodeSpan> try_take_from(NodeStackIndex node, SpanClass span_class,
                                                                     StackHead observed,
                                                                     ::foundation::core::ByteCount bytes) noexcept;

private:
    friend struct detail::NodeSpanDoor;
    friend class SpanFeedDoor;
    // The testing door that stops a flip between its two exchanges
    // (foundation/heap/RootTesting.h).
    friend class detail::RootTestingDoor;

    // The heads of the aged stacks of one node (the purge), on lines of their own, and the bytes to
    // the end of the third line.
    struct alignas(64) AgedStacks final {
        ::foundation::core::Atomic<StackHead> older[kSpanClassCount]{};
        ::foundation::core::Atomic<StackHead> purged[kSpanClassCount]{};
        std::uint8_t spare[192 - 8 * kAgedStackCount * kSpanClassCount]{};
    };

    // A free span that a take popped, and the bytes from its start that can hold data (zero
    // and poison).
    struct FreeSpan final {
        SpanBuilt record;
        ::foundation::core::ByteCount written{std::size_t{0}};
    };

    // A span that a step of the purge popped: the written bytes that it keeps, and the ones after
    // them that go back.
    struct PurgePart final {
        SpanBuilt record;
        ::foundation::core::ByteCount kept{std::size_t{0}};
        ::foundation::core::ByteCount bytes{std::size_t{0}};
    };
    // The spans of one step.  Each part holds one unit or more, so this count is the most of a step.
    static constexpr std::size_t kMostPurgeParts =
        kSpanPurgeBytesPerStep.raw() / ::foundation::core::kHugePageBytes.raw();
    using PurgeParts = ::foundation::core::FixedList<PurgePart, kMostPurgeParts>;

    // The heads of the stacks of one node, the heads of its huge stacks, and
    // the demand word of each huge class, on lines of their own, and the
    // bytes to the end of the third line.
    struct alignas(64) NodeStacks final {
        ::foundation::core::Atomic<StackHead> heads[kSpanClassCount]{};
        ::foundation::core::Atomic<StackHead> huge_heads[kHugeSpanClassCount]{};
        ::foundation::core::Atomic<std::uint32_t> huge_demand[kHugeSpanClassCount]{};
        std::uint8_t spare[192 - 8 * kSpanClassCount - 8 * kHugeSpanClassCount - 4 * kHugeSpanClassCount]{};
    };

    // The span of a record back onto the stack of its class on its node, or
    // its unmap.  The end of a NodeSpan and of an UnwrittenSpan calls it.
    void give_(SpanBuilt record) noexcept;

    // The same give for the span whose first byte is first and whose request
    // held bytes, from an owner that keeps no record (the unit table).  An
    // address that is the first byte of no span, and more bytes than the span
    // holds, end the process.  Complexity: the two loads of the table, and the
    // give.
    void give_at_(AddressWord first, ::foundation::core::ByteCount bytes) noexcept;

    // The two arms of a give: the span of the record onto one of its stacks,
    // or the unmap of the span and the record onto the stack of free records.
    // A span whose unmap the kernel refuses is then a kept span.  The unmap stays
    // out of line, because each give onto a stack would pay for its frame.
    void hold_on_stack_(SpanBuilt record, SpanStack stack) noexcept;
    [[gnu::noinline]] void unmap_span_(SpanBuilt record) noexcept;
    // The unmap of the span of a record that the caller popped from a stack, and
    // the record onto the stack of free records.  False when the kernel refused
    // it: the span is then on its stack again, with its entry of the unit table.
    [[nodiscard]] bool try_unmap_span_(SpanBuilt record) noexcept;
    // The unmap of the range of a record that the caller holds alone.  False when the
    // kernel refused it at the most mappings of the process: the record then holds its
    // range and its entry of the unit table as before.  Each other error is a defect, and
    // it ends the process.
    [[nodiscard]] bool try_end_range_(SpanBuilt record) noexcept;

    // The pieces of the kept spans.  keep_span_ takes a span whose unmap the kernel just
    // refused, and it gives the pages back.  return_kept_pages_ asks the kernel to take the
    // pages of such a span, unless it has them.  hold_kept_ is the push of such a span with its
    // poison.  pop_kept_ gives the smallest kept span that holds the bytes, or none.
    // Complexity: linear in the kept spans.
    [[gnu::cold, gnu::noinline]] void keep_span_(SpanBuilt record) noexcept;
    void return_kept_pages_(SpanBuilt record) noexcept;
    void hold_kept_(SpanBuilt record, KeptStack stack) noexcept;
    [[nodiscard, gnu::cold, gnu::noinline]] ::foundation::core::Option<FreeSpan>
    pop_kept_(::foundation::core::ByteCount wanted) noexcept;
    // The stacks of the kept spans.  A search for a span reads the stack of the next tries first,
    // because a refused span moves from that one to the other one.
    [[nodiscard]] ::foundation::core::Atomic<StackHead>& kept_stack_(KeptStack stack) noexcept;
    [[nodiscard]] bool holds_kept_(KeptStack stack) const noexcept;
    [[nodiscard]] bool has_kept_() const noexcept;
    // The tries of the unmaps.  start_kept_round_ gives the stack of the next tries, after the two
    // changed their parts when it was empty.  unmap_kept_of_ tries at most most spans of a stack.
    // Complexity: one unmap and one decommit for each tried span.
    [[nodiscard]] KeptStack start_kept_round_() noexcept;
    void unmap_kept_of_(KeptStack stack, std::size_t most) noexcept;
    [[gnu::cold, gnu::noinline]] void unmap_some_kept_() noexcept;
    [[gnu::cold, gnu::noinline]] void unmap_each_kept_() noexcept;
    // The policy of a request on the range of a record whose pages went back.  A refused bind
    // keeps the policy that the range has (the fallbacks of foundation/os/PageSource.h).
    void bind_range_(SpanBuilt record, ::foundation::os::Placement const& placement) noexcept;
    // The bytes of the span that the kernel did not get back.
    [[nodiscard]] ::foundation::core::ByteCount held_bytes_of_(SpanBuilt record) const noexcept;
    // Empties the entry of the unit table of the span of the record, and then lets end unmap the
    // range of the record.  It gives what end gives.  The kernel can give an unmapped range to
    // another thread at once, and that thread must find the entry empty.  So no other code ends the
    // range of a record.
    template <class End>
    auto end_range_(SpanBuilt record, End end) noexcept {
        auto held = records_.view().at(record);
        units_.clear_(AddressWord{std::uint64_t{held->first_}}, record);
        return ::foundation::linear::call_lent(end, held->reservation_);
    }
    // Runs body with the reservation of the span of a record that the caller holds, and puts the
    // reservation back into the record.
    template <class Body>
    void with_reservation_(SpanBuilt record, Body const& body) noexcept {
        auto held = records_.view().at(record);
        ::foundation::os::Reservation span =
            held->reservation_.take().expect("the record of a mapped span holds its reservation");
        ::foundation::linear::call_lent(body, span);
        held->reservation_.fill(static_cast<::foundation::os::Reservation&&>(span));
    }
    // The push of a give and of a refused unmap, with no count.
    void return_to_stack_(SpanBuilt record, SpanStack stack) noexcept;
    // The record of an unmapped span onto the stack of free records.
    void free_record_(SpanBuilt record) noexcept;

    // The pieces of a take (src/foundation/alloc/Spans.cpp).
    [[nodiscard]] ::foundation::core::Option<SpanBuilt> pop_(::foundation::core::Atomic<StackHead>& head) noexcept;
    [[nodiscard]] ::foundation::core::Option<SpanBuilt> pop_from_(::foundation::core::Atomic<StackHead>& head,
                                                                  StackHead observed) noexcept;
    void push_(::foundation::core::Atomic<StackHead>& head, SpanBuilt record) noexcept;
    [[nodiscard]] ::foundation::core::Result<SpanBuilt, AllocError> fresh_record_() noexcept;
    // A free span of the class from the stacks of one node, the huge stack first, or none.
    [[nodiscard]] ::foundation::core::Option<SpanBuilt> pop_free_(NodeStacks& stacks, SpanClass span_class) noexcept;
    // The record of a fresh mapping of the bytes at the placement, which span_of_ turns into
    // the span of its owner.
    [[nodiscard]] ::foundation::core::Result<SpanBuilt, AllocError>
    map_fresh_(::foundation::os::Placement const& placement, ::foundation::core::ByteCount mapped_bytes,
               ::foundation::core::Option<SpanStack> const& stack) noexcept;
    // The span of a record that a take popped or mapped, with the start of its life.
    [[nodiscard]] UnwrittenSpan span_of_(SpanBuilt record, ::foundation::core::ByteCount bytes,
                                         SpanOrigin origin) noexcept;
    // The same span for a free span that can have purged bytes.
    [[nodiscard]] UnwrittenSpan reused_span_of_(FreeSpan const& free, ::foundation::core::ByteCount bytes) noexcept;

    // The aged stacks of the nodes (the purge).  The purger maps them at the first flip that moves a
    // span, and it starts the ones of each node up to the last node that had a free span.  So a
    // process with no purge holds no page of them, and a purge writes only the lines of the nodes
    // of its host.  try_start_aged_ gives false when the kernel gives no address space.  aged_of_
    // takes a node whose stacks started.
    [[nodiscard]] bool has_aged_() const noexcept { return aged_nodes_.load_acquire() != 0; }
    [[nodiscard]] bool has_aged_of_(NodeStackIndex node) const noexcept {
        return node.raw() < aged_nodes_.load_acquire();
    }
    [[nodiscard]] bool try_start_aged_(NodeStackIndex last) noexcept;
    [[nodiscard]] AgedStacks& aged_of_(NodeStackIndex node) const noexcept;

    // The pieces of a purge (the purge).  Each pop of an aged stack goes through pop_aged_,
    // except the one of the purger: it takes the purged bytes out of the record.
    [[nodiscard]] ::foundation::core::Option<FreeSpan> pop_aged_(::foundation::core::Atomic<StackHead>& head) noexcept;
    // The rest of a take whose node stack is empty: a fresh mapping of the units on the node, or
    // what the free spans can do for a refused one (the refusals).  It stands out of line, so the
    // take from a node stack pays for no frame of it.  Each step of it stands in place.
    [[nodiscard, gnu::flatten, gnu::noinline]] ::foundation::core::Result<UnwrittenSpan, AllocError>
    take_fresh_(SpanRequest const& request, ::foundation::core::NonZeroCount units,
                ::foundation::core::Option<::foundation::os::NumaNodeId> node) noexcept;
    // The same in a source whose purge moved a span: a free span of the class of the units, or a
    // fresh one.
    [[nodiscard, gnu::cold, gnu::noinline]] ::foundation::core::Result<UnwrittenSpan, AllocError>
    take_aged_or_fresh_(SpanRequest const& request, ::foundation::core::NonZeroCount units,
                        ::foundation::core::Option<::foundation::os::NumaNodeId> node) noexcept;
    // A free span for a take that found its node stack empty: from the older stack, and after the
    // end of a flip from the node stack, the older stack and the purged stack, or none.
    [[nodiscard]] ::foundation::core::Option<FreeSpan> pop_past_node_stack_(SpanStack own) noexcept;
    void wait_for_flip_() const noexcept;
    [[nodiscard]] PurgeStep purge_older_() noexcept;
    // Pops spans off the older stacks for one step, up to the bytes of a step and to the most spans,
    // and gives the progress of the step.
    [[nodiscard]] PurgeProgress pop_parts_(PurgeParts& parts, ::foundation::core::ElementCount most) noexcept;
    // Gives the pages of the parts back in one call, and puts each span onto its next stack.
    void give_parts_back_(PurgeParts const& parts, PurgeCensus& census) noexcept;
    void settle_part_(PurgePart const& part, bool is_refused, PurgeCensus& census) noexcept;
    void flip_() noexcept;
    // The two exchanges of a move: the chain of a stack, which is empty then, and the same chain
    // onto an empty stack.
    [[nodiscard]] SpanLink detach_chain_(::foundation::core::Atomic<StackHead>& head) noexcept;
    void attach_chain_(::foundation::core::Atomic<StackHead>& head, SpanLink chain) noexcept;
    // The mark of a flip, from before its first exchange to after its last one.
    void begin_flip_() noexcept;
    void end_flip_() noexcept { flip_mark_.store_release(0U); }

    // What the free spans can do for a request whose mapping the kernel refused (the refusals).
    // The take waits for its turn for at most longest_wait.
    [[nodiscard, gnu::cold, gnu::noinline]] ::foundation::core::Result<UnwrittenSpan, AllocError>
    serve_refused_(SpanRequest const& request, ::foundation::core::ByteCount mapped_bytes,
                   ::foundation::core::Option<SpanStack> const& stack,
                   ::foundation::os::Nanoseconds longest_wait) noexcept;
    // The second request of a caller that take_unwritten() refused just before, for the reason.
    // It does the steps of a refused take, and it waits for no other take (the turn).
    [[nodiscard, gnu::cold, gnu::noinline]] ::foundation::core::Result<UnwrittenSpan, AllocError>
    take_again_(SpanRequest const& request) noexcept;
    // The smallest free span of the class or of a larger one, from the stacks, the aged stacks
    // and the huge stacks of any node, then the smallest kept span that holds the bytes, or none.
    // A request with no stack gets only a kept span.
    [[nodiscard]] ::foundation::core::Option<FreeSpan>
    pop_from_each_node_(::foundation::core::Option<SpanStack> const& stack,
                        ::foundation::core::ByteCount wanted) noexcept;
    [[nodiscard]] ::foundation::core::Option<FreeSpan> pop_fitting_(SpanClass span_class) noexcept;
    [[nodiscard]] ::foundation::core::Option<FreeSpan> pop_of_class_(SpanClass span_class) noexcept;
    // False when the kernel would refuse a mapping of the bytes also after the unmap of each free
    // span (the refusals).
    [[nodiscard]] bool can_unmaps_help_(::foundation::core::ByteCount wanted) const noexcept;
    // Unmaps one free span: a purged one first, because a later take loses no page with it, then
    // the smallest, and the spans of the huge stacks last.  False when no span is free, and when
    // the kernel refused the unmap.
    [[nodiscard]] bool unmap_one_free_span_() noexcept;
    // The bytes of the free spans, by a walk of the links of each stack.  A thread that takes or
    // gives a span during the walk can lead it to another stack, so the count is then an estimate.
    // Complexity: linear in the free spans, and at most the records of the source for each stack.
    [[nodiscard]] ::foundation::core::ByteCount count_free_bytes_() const noexcept;
    // The records from the head on, at most the records that the source built.
    [[nodiscard]] std::size_t count_from_(::foundation::core::Atomic<StackHead> const& head) const noexcept;

    // The units that the census of the span of the record measured huge.
    [[nodiscard]] ::foundation::os::SpanUnitSet huge_units_of_(SpanBuilt record) const noexcept;

    // A miss of the huge stack of the class on the node: one more span of
    // demand, up to its cap, and the wake of a parked broker (the demand).
    void note_huge_miss_(NodeStacks& node, HugeSpanClass huge_class) noexcept;

    // The demand of the huge class on the node, with acquire order.
    [[nodiscard]] std::uint32_t huge_demand_(NodeStackIndex node, HugeSpanClass huge_class) const noexcept {
        return nodes_[node.raw()].huge_demand[huge_class.raw()].load_acquire();
    }

    // The feed of a broker (the demand): puts a booked span on the huge stack
    // of its class on its node, and lowers the demand of that stack by one.
    // The span comes back when its census did not measure its own range or
    // holds a unit of base pages, when its units are no class, when it is
    // bound to no node with stacks, when the registry holds no free record, or
    // when the kernel gives no address space for the unit table.
    [[nodiscard]] ::foundation::core::Option<::foundation::os::BookedSpan>
    feed_(::foundation::os::BookedSpan&& span, ::foundation::os::SpanCensus census) noexcept;

    // The counts of a source (SpanCounts): a tally of each take and give, and
    // the count of feeds, which rises with release.  A waiter on a feed reads
    // that count as the sign that the fed span is on its stack, so the count
    // orders the push before it.
    struct SpanTallies final {
        ::foundation::core::Tally fresh_maps{};
        ::foundation::core::Tally stack_takes{};
        ::foundation::core::Tally stack_gives{};
        ::foundation::core::Tally unmaps{};
        ::foundation::core::Tally huge_takes{};
        ::foundation::core::Tally huge_misses{};
        ::foundation::core::Atomic<std::uint64_t> feeds{0U};
    };

    // The registry and its table, which do not move, and the stacks, the free
    // records and the counts, each one atomic.
    SpanRegistry registry_;
    RecordTable<SpanRecord, SpanRegistryTag> const records_;
    // The records by the address of their spans.
    SpanUnitTable units_{};
    NodeStacks nodes_[kNodeStackCount]{};
    alignas(64)::foundation::core::Atomic<StackHead> free_records_{};
    // The mark of the process whose thread has the turn of the refused takes, or zero (the
    // refusals), and the mark of the process whose purger is in the middle of a flip, or zero (the
    // purge).
    ::foundation::core::Atomic<std::uint64_t> refusal_turn_{0U};
    ::foundation::core::Atomic<std::uint64_t> flip_mark_{0U};
    // The aged stacks of node 0, and the count of the nodes whose aged stacks started.  The count is
    // zero before the first flip that moves a span.  A take of a process with no purger reads no
    // other word of the purge.
    ::foundation::core::Atomic<AgedStacks*> aged_first_{nullptr};
    ::foundation::core::Atomic<std::uint32_t> aged_nodes_{0U};
    ::foundation::core::Atomic<std::uint32_t> next_record_{0U};
    // The count of the kept spans, also of the ones that a thread has in its hand for a try or for
    // a search, so a take and a give read one word.  Then their two stacks, which hold no other
    // span, and the stack of the next tries.
    ::foundation::core::Atomic<std::uint32_t> kept_count_{0U};
    ::foundation::core::Atomic<KeptStack> kept_turn_{KeptStack::first};
    ::foundation::core::Atomic<StackHead> kept_[kKeptStackCount]{};
    ::foundation::core::CacheLine<SpanTallies> tallies_{};
    // The word on which a broker that feeds the source parks.  A miss of a
    // huge stack wakes it after it raised a demand word (the demand).  The
    // source lives in plain memory, so a child of fork() inherits its parked
    // mark: the first miss of the child issues one futex wake with no waiter,
    // which is harmless.
    alignas(64)::foundation::os::WakeWord demand_wake_{};
    // The reservation of the aged stacks, which the purger puts here one time.  Only the end of the
    // source reads it, so no thread takes it out.
    ::foundation::core::HandoffSlot<::foundation::os::Reservation, SpanSource, SpanAgedReserve> aged_range_{};
};

namespace detail {

// The take of the span source of the process, out of line.  The root of the
// allocator holds the source (foundation/alloc/Root.h).
[[nodiscard]] ::foundation::core::Result<NodeSpan, AllocError> take_process_span_(SpanRequest request) noexcept;

// The span source of the process, which lives for the process: the source
// that the broker of huge pages feeds (huge stacks and demand).  Only
// SpanFeedDoor calls it.
[[nodiscard]] SpanSource& process_span_source_() noexcept;

// The address of a span of the source of the process, on the node of the
// calling thread, for an owner that keeps no record of it, and the give of
// such a span by its address (the unit table).  Only the door of the ambient
// blocks calls them (foundation/alloc/AmbientBlock.h).  The bytes are the
// rounded bytes of a layout.  try_take_block_span_ gives the address 0 for a
// refusal.  take_block_span_ is the second request of a caller that got it: it
// gives the refusal of the root or of the source, and it waits for no other
// refused take (the turn).  Their span can hold old bytes, and the two zeroed
// forms give one whose bytes read zero (zero and poison).  The huge form is for a
// thread that writes the first bytes now and can wait (the huge pages of a take).
// The two stackless forms give a span that its give unmaps (the spans), and the
// second one gives one whose bytes read zero.
// src/foundation/alloc/Spans.cpp holds the bodies.
[[nodiscard, gnu::cold, gnu::noinline]] ::foundation::core::Result<AddressWord, TakeRefusal>
take_block_span_(::foundation::core::ByteCount bytes) noexcept;
[[nodiscard, gnu::cold, gnu::noinline]] AddressWord try_take_block_span_(::foundation::core::ByteCount bytes) noexcept;
[[nodiscard, gnu::cold, gnu::noinline]] AddressWord try_take_huge_block_span_(::foundation::core::ByteCount bytes,
                                                                              ::foundation::core::ByteCount written_now,
                                                                              ::foundation::core::Block block) noexcept;
[[nodiscard, gnu::cold, gnu::noinline]] ::foundation::core::Result<AddressWord, TakeRefusal>
take_zeroed_block_span_(::foundation::core::ByteCount bytes) noexcept;
[[nodiscard, gnu::cold, gnu::noinline]] AddressWord
try_take_zeroed_block_span_(::foundation::core::ByteCount bytes) noexcept;
[[nodiscard, gnu::cold, gnu::noinline]] AddressWord
try_take_stackless_block_span_(::foundation::core::ByteCount bytes) noexcept;
[[nodiscard, gnu::cold, gnu::noinline]] AddressWord
try_take_zeroed_stackless_block_span_(::foundation::core::ByteCount bytes) noexcept;
[[gnu::cold, gnu::noinline]] void give_block_span_(AddressWord first, ::foundation::core::ByteCount bytes) noexcept;

}  // namespace detail

// The counts of the span source of the process, each one read with acquire.
[[nodiscard]] SpanCounts process_span_counts() noexcept;

// The gate of the mint: the allocation capability.
template <class Marker>
concept CanMintNodeSpan = ::foundation::core::AllocationCapability<Marker>;

// A span of the request from the span source of the process, or the
// AllocError of the request (the spans).  The allocation capability comes
// first, so each mapping shows at its call.  Complexity: the take of
// SpanSource::take, and one test of the state of the root.
template <class Marker>
    requires CanMintNodeSpan<Marker>
[[nodiscard]] ::foundation::core::Result<NodeSpan, AllocError> mint_node_span(Marker /*allocation*/,
                                                                              SpanRequest request) noexcept {
    return detail::take_process_span_(request);
}

}  // namespace foundation::alloc
