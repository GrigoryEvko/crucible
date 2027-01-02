#pragma once

// The page source door of the base: a range of address space that a
// Reservation owns, and the calls that commit, release, place and advise its
// pages.  An allocator of the base takes each of its pages from this door.
//
// Reservation
//   reserve(bytes, alignment) maps bytes of address space with no access and
//   with no reserve of swap (PROT_NONE, MAP_NORESERVE), at the alignment of a
//   page or of a huge page.  No page of the range has a frame, and the range
//   counts toward no limit of committed memory.  The Reservation owns the
//   map: it moves, it does not copy, and its destructor unmaps the whole
//   range.  A count of bytes that is not a whole count of pages rounds up.
//   reserve(bytes, alignment, cap) refuses with enomem each request above
//   the cap and issues no call, so a caller can run the path of a refused
//   reserve in each build.
//   reserve_counted(bytes, alignment) maps the bytes with no access too, but
//   with no MAP_NORESERVE.  The kernel then counts the bytes at the commit, and
//   under vm.overcommit_memory=0 it refuses a commit of more bytes than the
//   memory and the swap of the host together.  A commit of a range of
//   reserve() passes that check with each size.  The kernel compares one
//   commit with the host, so many commits that fit one by one can still pass
//   the memory of the host.  It also counts each such area at a fork.
//   reserve_read_write(bytes, alignment) maps the bytes for reads and writes
//   at once, for an owner that commits its whole range at once.  Its commit
//   changes no access, so it neither splits the area of the map nor merges
//   it with a neighbor area.  A merge holds the lock of the neighbor area, and
//   each fault in that area waits for the lock of the whole map then.
//
// Closed parts
//   reserve_closed(bytes, alignment) is for an owner of far more address space
//   than it uses.  Each part is closed at first, and open_part(range) opens one
//   before its first touch.  A touch of a closed part ends the process with
//   SIGSEGV.  A commit of such a reservation issues no call, so it does not open
//   the part.
//   After mlockall(MCL_FUTURE), the kernel gives each part that opens all its
//   frames.  So the door asks for a lock of each page at its first touch
//   (MLOCK_ONFAULT) when the process locks the reservation.  Each page that the
//   process uses is then locked, as the program wants, and no other page has a
//   frame.  mlockall(MCL_CURRENT) gives each map that the process can write all its
//   frames, whatever lock it had, and it gives a closed part none.
//   No door closes a part again.  The kernel can join a map that the process can
//   write with a written map beside it.  When a part of that map then closes, it
//   counts as written memory, and the core dump of the process walks each page of
//   it.  For 32 TiB, that walk takes hours.
//
// Ranges
//   A ReservedRange is a part of one reservation: an offset from its first
//   byte and a count of bytes, each a whole count of pages.  Only range() and
//   whole() of a Reservation make one.  commit() of a ReservedRange gives a
//   CommittedRange, and only commit() makes one.  A range holds no address:
//   it holds the Identity of its reservation (foundation/core/Identity.h),
//   which the reserve takes from the counter of the process, and the first
//   byte of the reservation when the range was made.  Each call of a
//   Reservation compares the two with its own.  A range of a different
//   reservation, or of an ended reservation whose address a later one took,
//   ends the process, because no two reservations of the process have one
//   Identity.  The size of a reservation only grows, so a range of this
//   reservation lies inside it.  So no range reaches memory outside a live
//   reservation.  grow() can move the first byte, and each range of the old
//   place then ends the process at its next use.
//
// Calls
//   commit(range)          mprotect to read and write, and no call for a
//                          reservation of reserve_read_write or for the one
//                          of a span that the span source mapped, which it
//                          commits whole.  The pages fault in at their first
//                          touch, and each reads zero
//   part_of(range, start, bytes)
//                          a part of a committed range, with no call
//   decommit(range, kind)  MADV_DONTNEED or MADV_FREE, and
//                          MADV_DONTNEED_LOCKED for a range that a lock
//                          holds.  The range keeps its access, and a page of
//                          either DONTNEED reads zero again
//   decommit_all(ranges)   decommit of at most kMaxDecommitRanges ranges with
//                          one process_madvise of the own process, which
//                          passes MADV_DONTNEED_LOCKED.  That advice takes a
//                          range with a lock and one with none
//   decommit_each(ranges, owners)
//                          the same call for ranges of more than one
//                          reservation
//   offer(range)           MADV_FREE alone: the kernel takes a page of the
//                          range when it needs memory (the offers)
//   offer_all(ranges)      the offer of at most kMaxDecommitRanges ranges with
//                          one process_madvise of the own process
//   bind(range, placement) mbind with MPOL_PREFERRED_MANY for one node,
//                          MPOL_INTERLEAVE for a set of nodes, or MPOL_LOCAL for
//                          the node of each first touch (the balancing)
//   bind_to_node(range, node, form)
//                          the bind to one node in one of two forms, which keep
//                          two neighbour ranges apart (the forms of a policy)
//   advise_huge(range, placement)
//                          MADV_HUGEPAGE, after mbind with MPOL_PREFERRED for one
//                          node (the policy of one node)
//   advise_no_huge(range)  MADV_NOHUGEPAGE
//   take_base_pages(range, placement)
//                          advise_no_huge, and then bind
//   take_huge_units(block, range, placement)
//                          advise_huge, one write for each unit of 2 MiB, and then
//                          take_base_pages
//   advise_wipe_on_fork(range)
//                          MADV_WIPEONFORK: a child of fork() reads the range
//                          as zeros.  map_wipe_on_fork_region gives an owner
//                          of such a range
//   census(range)          PAGEMAP_SCAN with PAGE_IS_HUGE: the 2 MiB units
//                          of the range that a huge page maps (the spans).
//                          state_census(key, range, huge) gives a census
//                          with the huge units that a test states, so a fake
//                          source reports huge units on any host.  Its key
//                          comes only from the test door of
//                          fixy/os/SpanCensus.h
//   collapse(range)        MADV_COLLAPSE of each whole huge page
//   populate(range)        MADV_POPULATE_WRITE
//   populate_by_kernel(range)
//                          MADV_POPULATE_WRITE with no fallback that writes:
//                          a kernel below 5.14 leaves the pages to fault in
//                          at their first touch, and each other refusal
//                          gives its Errno
//   node_of_first_page(range)
//                          move_pages with no target node: the census of the
//                          node of the first page
//   grow(bytes)            mremap of the whole reservation to more bytes
//   try_unmap()            munmap of the whole reservation, for an owner that
//                          can keep the range when the kernel refuses it
//   current_node()         the node of the CPU of the calling thread, through
//                          the getcpu of the vDSO door (foundation/os/Vdso.h)
//   read_host_memory()     sysinfo: the memory and the swap of the host
//   host_page_bytes()      the bytes of a page of the host, with no call
//   admits_commit(bytes)   whether the kernel admits a commit of the bytes, by
//                          a map that ends in the call
//
// Refused unmaps
//   The kernel joins neighbor maps of one kind into one mapping.  An unmap inside
//   one mapping leaves two, so the kernel refuses it with enomem while the process
//   has its most mappings (vm.max_map_count).  A Reservation that ends has no owner
//   that could keep its range, so the door of foundation/os/RangeEnd.h keeps it and
//   unmaps it at a later end.  An owner that can use the range again asks
//   try_unmap() first.
//
//   A map at an alignment takes more bytes than its range, and the door unmaps the
//   edges: the head before the range and the tail after it.  An edge whose unmap the
//   kernel refuses stays mapped, and the reservation counts its pages.  So the end of
//   the reservation gives the range and its edges back in one call.  No range of a
//   reservation reaches an edge, size() counts none, and no code touches a page of
//   one.
//
// Spans
//   A span is a reservation of whole 2 MiB units at the alignment of a unit,
//   one mapping of its own.  book_span makes one with huge pages where the
//   host gives them, and its census tells which units got one.  A booking
//   takes the proofs of Linux 6.10 and 6.7 (BookingFloor), and booking_arm_of
//   asks for huge pages only with pages of 4 KiB, where one unit is one huge
//   page.  A fault of a range with MADV_HUGEPAGE can run compaction and
//   reclaim on the faulting thread, so only a thread that may wait calls
//   book_span, and the span then holds MADV_NOHUGEPAGE: no later fault of it
//   waits for compaction.
//
// Places of spans
//   ReserveAlignment::span_place starts a reservation on a unit of 2 MiB, at
//   the next of the 16 places that a period of 32 MiB has (kSpanPlacePeriod).
//   A count of the process gives the place, and no clock and no random number.
//   Spans that follow each other stand side by side, from the top down, with
//   2 MiB that no mapping holds for each 32 MiB of spans.  A span larger than
//   32 MiB counts as 32 MiB, and a reservation of any other count of bytes counts
//   its whole units of 2 MiB.  The map takes the room of one period more, and
//   the door gives the room back at once, or with the span when the kernel
//   refuses that (the refused unmaps).  For spans of a power of two of
//   units, or of more than a period, two spans in a row have different places.
//   So has each two of 15 such spans of one size in a row.  Both hold for each
//   address that the kernel gives.
//
//   The place prevents a loss on the cores of AMD.  Their first cache finds
//   the way of a line by a tag of 8 bits that it folds from the bits 12 to 27
//   of the address, each of the bits 12 to 19 with one of the bits 20 to 27.
//   Two lines with one tag and one set push each other out.  Two starts on 2 MiB
//   that are equal modulo 32 MiB can have such lines less than 32 KiB from
//   their starts, and starts that are equal modulo 256 MiB have them at each
//   offset.  With spans of a power of two side by side, each span meets the
//   next one: on Zen 4, a copy of 16 KiB between the starts of two spans of
//   64 MiB then takes 454 ns in place of 280 ns, and at 128 MiB a copy of 8 KiB
//   takes 224 ns in place of 117 ns.  Other cores lose nothing by a place.
//
//   A gap costs address space and no memory.  It ends a mapping of the kernel,
//   which joins spans side by side into one.  So the spans take at most one
//   mapping for each 32 MiB, or one for each span above that size.
//   A place is no promise for each pair: the places come back after 15 spans,
//   and a span that a caller takes again can meet any older one.
//
// Balancing
//   A kernel with more than one node takes the pages of a process away from time to
//   time, to learn which node uses them (kernel.numa_balancing).  The next touch of
//   each page is then a fault, on the thread that touches it, and the walk over the
//   pages runs on a thread of the process too.  The kernel passes over a range that has
//   a policy of its own.  So the owner of a range that a hot path reads or writes binds
//   the range before its first touch, one time for each map.  Placement::first_touch
//   puts each page on the node where a thread with no policy puts it.
//
//   The kernel moves no page of a bound range to a thread that went to another node.  A
//   decommit, a commit and a child of fork() keep the policy.
//
// Policy of one node
//   The kernel has two policies for a range that prefers one node, and each one keeps another kind
//   of page near (foundation/os/MemoryPolicyWords.h).  So the door that says which pages the range
//   wants also gives the policy:
//     bind         MPOL_PREFERRED_MANY, for pages of the base size.  They stay near also while
//                  the kernel frees memory of that node
//     advise_huge  MPOL_PREFERRED, for huge pages.  When the node has no free huge page, the
//                  range gets base pages and no huge page of another node
//   The last of the two calls decides for the pages that get a frame later.  An owner that wants
//   huge pages and then base pages calls take_huge_units, which gives the two policies in order.
//
// Forms of a policy
//   The kernel joins two neighbour ranges of one reservation into one mapping when they have
//   the same access and the same policy.  A page fault of a thread changes the lock word of
//   its mapping, so threads that write for the first time into one mapping share that word.
//   NodePolicyForm has two words for the policy of one node, which place each page in the same
//   way.  Two neighbours with different forms stay two mappings.  MPOL_INTERLEAVE with one node
//   is no such form: Linux 7.2 takes its pages from another node while the kernel frees memory
//   of that node (foundation/os/MemoryPolicyWords.h).
//
// Offers
//   An offered page keeps its frame until the kernel needs memory.  So an owner that uses the page
//   again takes no page fault, and the kernel can take it with no write to a swap.  A page that the
//   kernel took reads zero, and each other one keeps its old bytes.  Nobody knows which of the two
//   a page holds, so an offered page is no promise of zero bytes.  The first write to a page ends its
//   offer, and a read does not.  The resident bytes of the process and the charge of its cgroup fall
//   when the kernel takes the page.  Before that, the page counts as LazyFree in smaps_rollup, as
//   MemAvailable of the host, and as inactive_file of the cgroup.
//   The kernel passes over three kinds of pages, and its answer does not tell so.  Such a page keeps its
//   bytes as a page with no offer, and a later shortage writes it to the swap.
//     - A page that a parent and a child of a fork share
//     - One of the last pages that another processor took.  It keeps at most 31 of them in a batch of its
//       own until its next page faults
//     - A page that is off the lists of the kernel at that moment, because a shortage of the host looks at
//       it.  In a cgroup at its limit, these were one or two of 1,000 pages.
//
// Fallbacks
//   A request that cannot fail stays a request that cannot fail.  Each call
//   that can be refused has a result that names what the range got, and the
//   caller takes that result in place of an error:
//     decommit    a refused MADV_FREE, as a kernel below 4.5 gives, takes
//                 MADV_DONTNEED, and the result names the kind that ran.
//                 The kernel refuses MADV_DONTNEED with einval for a range
//                 that a lock holds, such as each range after a call of
//                 mlockall(MCL_FUTURE) anywhere in the process.  The door
//                 then takes MADV_DONTNEED_LOCKED, on Linux 5.18 or later.
//                 An older kernel, and each other refusal, give a
//                 DecommitRefusal with the error of the kernel, and the
//                 range keeps its frames and its bytes
//     decommit_all
//                 The kernel goes through the ranges in order, and it stops
//                 at the first one that it refuses.  One call also takes less
//                 than 2 GiB.  The kernel gives the bytes that it went
//                 through, so the door knows each range that the call gave
//                 back whole.  Each later range takes a decommit of its own.
//                 A kernel before 6.15 takes a decommit for each range, with
//                 no call of process_madvise.  So does a process whose filter
//                 of system calls refuses the call.  The door keeps that fact
//                 for the process when the call refused the first range and a
//                 decommit of that range alone works.  So one refused range
//                 does not end the one call for the process.  A filter belongs
//                 to a thread, and one such thread decides for each other one.
//                 So ask_again_for_ranges lets the next list ask again
//     offer       a refused MADV_FREE takes no other advice, so the range keeps
//                 its frames and its bytes.  The kernel refuses it with einval
//                 before Linux 4.5, and for a range that a lock holds, whose
//                 owner wants its frames
//     offer_all   as decommit_all, with an offer in place of each decommit
//     bind        a kernel before 5.15 refuses MPOL_PREFERRED_MANY, and the door
//                 then asks with MPOL_PREFERRED.  Each other refusal keeps the
//                 policy of the thread, and the result is the unknown placement
//     advise_huge a refused advice keeps the pages of the base size
//     collapse    a refused collapse keeps the pages of the base size
//     populate    a kernel below 5.14 refuses MADV_POPULATE_WRITE with
//                 einval, and the door then faults in each page with one
//                 atomic or of zero, which changes no byte.  A kernel that
//                 knows the advice and refuses it gives its Errno, an einval
//                 too, such as for a range that the process cannot write
//   reserve, commit and grow give the error of the kernel in their Result:
//   their caller can run out of address space or of memory, as with an
//   allocator of the C library.
//
// Sanitizers
//   The door issues each call through raw_syscall of foundation/os/Syscall.h.
//   In a build with ThreadSanitizer or AddressSanitizer, the primitive gives
//   the map and the unmap to the C library, so the sanitizer resets its
//   shadow of the range (rule R18).  So a poison of an owner of the pages
//   does not stay on a later map at the same addresses
//   (foundation/os/Poison.h).  The interceptor of AddressSanitizer resets the
//   shadow of a large range with a new map of its shadow pages, so the end of
//   a reservation of 1 TiB touches no page of shadow.  mremap stays raw: the
//   sanitizer has no interceptor of it.  The old range of a move is unmapped,
//   and the next map of its addresses goes through the interceptor, which
//   resets the shadow.  The new range of a move was free, and the unmap of
//   each range of the process went through the interceptor, so its shadow is
//   clean.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  The door file
// is src/foundation/os/PageSource.cpp, which issues raw_syscall.

#include <foundation/ByteSeal.h>
#include <foundation/NoObject.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Id.h>
#include <foundation/core/Identity.h>
#include <foundation/core/Index.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Side.h>
#include <foundation/core/Stamp.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FlagAdmitted.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/NumaNode.h>
#include <foundation/os/RootSet.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

class Reservation;

}  // namespace foundation::os

// The two makers of the key of a sleep of the allocator (sleep_for): the turn of a
// refused take, which src/foundation/alloc/Spans.cpp defines, and the wait of a heap for
// the end of a call of the purger, which src/foundation/alloc/PageStep.cpp defines.
namespace foundation::alloc::detail {

class RefusalTurn;
class RunBoxWait;

}  // namespace foundation::alloc::detail

namespace foundation::os {

// The door of the span source of the allocator to the reservation of a span.  The
// feed of a broker moves the one of a booked span into a record of the source, and
// the source commits the one of a fresh span whole.  The class has no definition
// here.  Its one definition is in foundation/alloc/Spans.h, which the home row of
// utils/rule-table.txt names.
class BookedSpanDoor;

}  // namespace foundation::os

namespace foundation::core {

// The door of a Reservation to the raw constructors of a View (the doors of
// the owners above this header of foundation/core/Region.h).  The invariant: a
// CommittedRange comes only from commit() of its Reservation, which maps its
// whole pages for reads and writes, and the range stays committed until the
// reservation decommits it or ends.  So its bytes are live while a reference
// to the reservation lives.  Reservation is the one friend, and a home owner
// row of utils/rule-table.txt keeps this definition in this header.
class CommittedRangeDoor final : ::foundation::NoObject<CommittedRangeDoor> {
    friend class ::foundation::os::Reservation;

    // The count committed bytes from first.
    [[nodiscard]] static View<std::uint8_t> committed_bytes_(std::uint8_t* first, std::size_t count) noexcept {
        return View<std::uint8_t>{first, count};
    }
};

}  // namespace foundation::core

namespace foundation::os {

using core::ByteCount;

// The first byte of a reservation: at the alignment of a page, at the
// alignment of a huge page of core::kHugePageBytes, or at that alignment and at
// the next place of a span (the places of spans).
enum class ReserveAlignment : std::uint8_t {
    page,
    huge_page,
    span_place,
};

// The period of the places of spans: 16 places, one for each huge page.
inline constexpr ByteCount kSpanPlacePeriod{16 * core::kHugePageBytes.raw()};

// What a reservation knows about the access of its pages.
enum class ReserveAccess : std::uint8_t {
    // The map gave no access.  A commit can have opened some parts since then, and the
    // reservation does not know which ones, so each commit asks the kernel.
    none,
    // Each page has read and write access, as reserve_read_write and commit_whole_ give.  In a reservation of
    // reserve_closed, only the parts that its owner opened have it (the closed parts).
    read_write,
};

// The largest count of bytes of a reserve that a caller permits (the
// reservation).
struct ReserveCapTag final {};
using ReserveCap = core::Id<ReserveCapTag, std::size_t>;

// Whether the host has a limit of all commits, which vm.overcommit_memory=2 turns on.
enum class HostCommit : std::uint8_t {
    limited,
    has_no_limit,
};
// The state of the host now.  A host that does not tell it counts as one with the limit.  Complexity: three calls.
[[nodiscard, gnu::cold]] HostCommit read_host_commit() noexcept;
// The same for this process, which can also have a limit of its own for the bytes that it can write (RLIMIT_DATA).  Both
// limits count an open page with no frame.  Complexity: at most four calls.
[[nodiscard, gnu::cold]] HostCommit read_process_commit() noexcept;

// The release of the pages of a committed range (the calls).
enum class PurgeKind : std::uint8_t {
    // MADV_DONTNEED: the kernel takes each frame back at once, and each page
    // reads zero at its next touch.
    dont_need,
    // MADV_FREE: the kernel takes a frame back only under memory pressure.
    // Until then a page keeps its bytes, and a write to the page keeps it.
    lazy_free,
    // MADV_DONTNEED_LOCKED: dont_need for a range that a lock holds.  Only a
    // decommit gives it, after the kernel refused dont_need.
    dont_need_locked,
};

// The refusal of a decommit (the fallbacks): the error of the kernel.  The
// range keeps its frames and its bytes.
struct DecommitRefusal {
    Errno error{};
};

// The step of a decommit after the kernel refused MADV_DONTNEED (the
// fallbacks).
enum class DecommitStep : std::uint8_t {
    // Give the refusal to the caller.
    give_refusal,
    // Release the range again with MADV_DONTNEED_LOCKED.
    take_locked_advice,
};

// The step after a refusal of MADV_DONTNEED on a kernel that has
// MADV_DONTNEED_LOCKED: the admitted arm of the row advise_dont_need_locked.
// Only einval is the answer for a range that a lock holds.  A kernel with no
// such word takes no second advice, and the decommit gives the refusal with
// no call of this step.  A test mints the proof for a release that has the
// word, so it reads each arm on each host.
[[nodiscard]] constexpr DecommitStep
step_with_locked_advice(Errno refused, FlagAdmitted<KernelFlag::advise_dont_need_locked> const& /*locked*/) noexcept {
    return refused == Errno::einval ? DecommitStep::take_locked_advice : DecommitStep::give_refusal;
}

// How long a refusal of process_madvise can hold (the fallbacks).
enum class RefusalReach : std::uint8_t {
    // For one call: the kernel had no memory for the call, or a signal came.
    one_call,
    // For each call of the process, when the kernel or a filter of its system calls
    // refuses the call itself.  The first range can give the same error: a device
    // mapping that other code put over it gives einval, and a seal gives eperm.  So
    // the door keeps the refusal only when the first range then goes back alone.
    each_call,
};

// The reach of a refusal of process_madvise that gave no range back.  A filter
// gives enosys or eperm.  A kernel that does not take the calling thread in place
// of a descriptor gives ebadf, and one that does not take the advice for the own
// process gives einval.
[[nodiscard]] constexpr RefusalReach reach_of_ranges_refusal(Errno refused) noexcept {
    bool const is_for_each_call =
        refused == Errno::enosys || refused == Errno::eperm || refused == Errno::ebadf || refused == Errno::einval;
    return is_for_each_call ? RefusalReach::each_call : RefusalReach::one_call;
}

// The meaning of an einval of MADV_POPULATE_WRITE (the fallbacks).
enum class PopulateEinval : std::uint8_t {
    // The kernel knows the advice, and refuses the range, such as a range that
    // the process cannot write.
    refuses_the_range,
    // The kernel does not know the advice, so the populate takes the fallback
    // of the row.
    names_an_old_kernel,
};

// The meaning of an einval of MADV_POPULATE_WRITE on a kernel that has the
// advice: the admitted arm of the row advise_populate_write.  The einval
// refuses the range.
[[nodiscard]] constexpr PopulateEinval
einval_with_populate(FlagAdmitted<KernelFlag::advise_populate_write> const& /*populate*/) noexcept {
    return PopulateEinval::refuses_the_range;
}

// The result of advise_huge (the fallbacks).
enum class HugePageAdvice : std::uint8_t {
    refused,
    advised,
};

// The pages of a range after a collapse (the fallbacks).
enum class PageKind : std::uint8_t {
    base,
    huge,
};

// The largest count of the 2 MiB units of a span that a census reads and a
// booking makes (the spans).  128 MiB, one bit for each unit in one word.
inline constexpr std::size_t kMaxSpanUnits = 64;

// A count of the 2 MiB units of a span, from 1 to kMaxSpanUnits.  No span
// holds zero units.
using SpanUnits = core::Ranged<1, kMaxSpanUnits>;

// A unit of a span, by its place from the first unit.
using SpanUnitIndex = core::Index<kMaxSpanUnits>;

// A set of the units of a span, one bit for each unit.
using SpanUnitSet = core::BitSet<kMaxSpanUnits, SpanUnitIndex>;

// The result of populate (the fallbacks).
enum class PopulateKind : std::uint8_t {
    // The kernel faulted in each page with MADV_POPULATE_WRITE.
    kernel,
    // A kernel below 5.14 does not know the advice, and the door faulted in
    // each page with one atomic or of zero (populate).
    touched,
    // A kernel below 5.14 does not know the advice, and the pages fault in at
    // their first touch (populate_by_kernel).
    deferred,
};

// The kind of a placement.
enum class PlacementKind : std::uint8_t {
    // No policy of the door: the pages take the policy of the thread that
    // touches them first.
    unknown,
    // The pages come from one node, and from another node only when that node
    // gives none (MPOL_PREFERRED_MANY of foundation/os/MemoryPolicyWords.h).
    node,
    // The pages come from the nodes of a set in turn (MPOL_INTERLEAVE).
    interleaved,
    // Each page comes from the node of the CPU that touches it first, whatever
    // policy the thread has (MPOL_LOCAL).
    first_touch,
};

// The form of the policy of one node (the forms of a policy).
enum class NodePolicyForm : std::uint8_t {
    // The word of the policy alone, as Reservation::bind gives it.
    plain,
    // The same word with the flag kMemoryPolicyStaticNodes.
    static_nodes,
};

// The NUMA placement of a range: unknown, one node, the nodes of a set, or
// the node of each first touch.  A placement is a plain value, and the
// default one is the unknown placement.
class Placement final {
public:
    constexpr Placement() noexcept = default;

    [[nodiscard]] static constexpr Placement unknown() noexcept { return Placement{}; }

    // The placement that keeps a range out of the balancing.
    [[nodiscard]] static constexpr Placement first_touch() noexcept {
        Placement placement{};
        placement.kind_ = PlacementKind::first_touch;
        return placement;
    }

    [[nodiscard]] static constexpr Placement on_node(NumaNodeId node) noexcept {
        Placement placement{};
        placement.kind_ = PlacementKind::node;
        placement.node_ = node;
        return placement;
    }

    // The interleave over the nodes of a set.  An empty set gives the
    // unknown placement.
    [[nodiscard]] static constexpr Placement interleaved(NumaNodeSet nodes) noexcept {
        Placement placement{};
        if (nodes.is_empty()) return placement;
        placement.kind_ = PlacementKind::interleaved;
        placement.nodes_ = nodes;
        return placement;
    }

    [[nodiscard]] constexpr PlacementKind kind() const noexcept { return kind_; }

    // The node of a placement of the kind node, and node 0 for each other
    // kind.
    [[nodiscard]] constexpr NumaNodeId node() const noexcept { return node_; }

    // The nodes of a placement of the kind interleaved, and the empty set for
    // each other kind.
    [[nodiscard]] constexpr NumaNodeSet nodes() const noexcept { return nodes_; }

    friend constexpr bool operator==(Placement const&, Placement const&) noexcept = default;

private:
    PlacementKind kind_ = PlacementKind::unknown;
    NumaNodeId node_ = NumaNodeId::constant<0>();
    NumaNodeSet nodes_{};
};

namespace side {

// The role of the offset of a range from the first byte of its reservation.
struct RangeStart final {};

}  // namespace side

using RangeStart = core::Side<side::RangeStart, ByteCount>;

namespace detail {

// The one builder of a reservation over a map.  src/foundation/os/PageSource.cpp
// defines it, so only the door makes a reservation.
struct PageSourceDoor;

}  // namespace detail

// A part of one reservation (the ranges).  Only the door makes a range, so
// each copy is user-provided: a range is then neither trivially copyable
// nor an implicit-lifetime type, and std::bit_cast and
// std::start_lifetime_as build none from bytes.
class ReservedRange final {
public:
    ReservedRange(ReservedRange const& other) noexcept
        : owner_{other.owner_}, origin_{other.origin_}, offset_{other.offset_}, bytes_{other.bytes_} {}
    ReservedRange& operator=(ReservedRange const& other) noexcept {
        owner_ = other.owner_;
        origin_ = other.origin_;
        offset_ = other.offset_;
        bytes_ = other.bytes_;
        return *this;
    }
    ~ReservedRange() = default;

    [[nodiscard]] ByteCount size() const noexcept { return ByteCount{bytes_}; }
    [[nodiscard]] RangeStart start() const noexcept { return core::side_as<side::RangeStart>(ByteCount{offset_}); }

private:
    friend class Reservation;
    friend class CommittedRange;
    friend struct detail::PageSourceDoor;

    ReservedRange(core::Identity owner, std::uintptr_t origin, std::size_t offset, std::size_t bytes) noexcept
        : owner_{owner}, origin_{origin}, offset_{offset}, bytes_{bytes} {}

    // The Identity of the reservation that made the range (the ranges).
    core::Identity owner_;
    std::uintptr_t origin_ = 0;
    std::size_t offset_ = 0;
    std::size_t bytes_ = 0;
};

// A part of one reservation that commit() gave read and write access (the
// ranges).  Each copy is user-provided, as for a ReservedRange.
class CommittedRange final {
public:
    CommittedRange(CommittedRange const& other) noexcept : reserved_{other.reserved_} {}
    CommittedRange& operator=(CommittedRange const& other) noexcept {
        reserved_ = other.reserved_;
        return *this;
    }
    ~CommittedRange() = default;

    [[nodiscard]] ByteCount size() const noexcept { return reserved_.size(); }
    [[nodiscard]] RangeStart start() const noexcept { return reserved_.start(); }

    // The reserved range of the same bytes.
    [[nodiscard]] ReservedRange reserved() const noexcept { return reserved_; }

private:
    friend class Reservation;
    friend struct detail::PageSourceDoor;

    explicit CommittedRange(ReservedRange const& reserved) noexcept : reserved_{reserved} {}

    ReservedRange reserved_;
};

// The most ranges of one decommit_all.  Their list takes about 2.5 KiB of the stack.
inline constexpr std::size_t kMaxDecommitRanges = 64;

// The ranges of one decommit_all, and a set of them by their places in the list.
using DecommitRanges = core::FixedList<CommittedRange, kMaxDecommitRanges>;
using DecommitRangeSet = core::BitSet<kMaxDecommitRanges>;

// True while the process can give many ranges back in one call.  It is false on a kernel before
// 6.15, and after a refusal of the call itself until a later list goes back in one call (the
// fallbacks).  Then decommit_all takes one call for each range.  A caller that waits for that
// work then asks for fewer ranges.  Complexity: O(1), with no call.
[[nodiscard]] bool has_call_for_ranges() noexcept;

// Lets the next list of two ranges or more ask for the one call again after a refusal of it.
// The purger of the host calls it at each flip, so a process whose filter refuses the call
// makes about one such call in a period.  Complexity: O(1), with no call.
void ask_again_for_ranges() noexcept;

// The census of a committed range of whole 2 MiB units (the spans): the
// Identity of its reservation and the start of the range, the count of its
// units, and the units that a huge page maps.  The kernel gave each bit at the
// census, and the kernel can split or move a huge page later, so a census is
// a fact of its time.  Only the door makes one.
class SpanCensus final {
public:
    [[nodiscard]] constexpr SpanUnits units() const noexcept { return units_; }
    [[nodiscard]] constexpr std::size_t huge_units() const noexcept { return huge_.size(); }
    [[nodiscard]] constexpr bool is_all_huge() const noexcept { return huge_units() == units_.raw(); }

    // The kind of a unit, or no value for a unit past the units.
    [[nodiscard]] constexpr core::Option<PageKind> kind_of(SpanUnitIndex unit) const noexcept {
        if (unit.raw() >= units_.raw()) return core::none;
        return core::some(huge_.test(unit) ? PageKind::huge : PageKind::base);
    }

    // True when the census measured the range: the range of the same
    // reservation, at the same start, of the same units.
    [[nodiscard]] bool is_census_of(CommittedRange const& range) const noexcept;

private:
    friend struct detail::PageSourceDoor;

    SpanCensus(core::Identity owner, RangeStart start, SpanUnits units, SpanUnitSet huge) noexcept
        : owner_{owner}, start_{start}, units_{units}, huge_{huge} {}

    core::Identity owner_;
    RangeStart start_;
    SpanUnits units_ = SpanUnits::constant<1>();
    SpanUnitSet huge_{};
};

// The door of a test to a stated census.  This layer is below the contexts,
// so the class has no definition here.  Its one definition is in
// fixy/os/SpanCensus.h, which the home row of utils/rule-table.txt names.  It
// makes the key only for a context that owns Test.
class StatedCensusDoor;

// The key of state_census.  The constructors are private, and the one friend
// is the door of a test above.  The copy is private too, so a key that a
// caller keeps in a variable passes to no call.
class [[nodiscard]] StatedCensusKey final {
    friend class StatedCensusDoor;

    constexpr StatedCensusKey() noexcept {}
    constexpr StatedCensusKey(StatedCensusKey const&) noexcept {}

public:
    StatedCensusKey& operator=(StatedCensusKey const&) =
        delete("a key of a stated census serves one call: make the key in the call of state_census");
};

// A census of the range with the huge units that a test states, with no
// call: the census of a fake source of huge pages.  No value when the range
// is not whole 2 MiB units from a whole unit of its reservation, when it
// holds more than kMaxSpanUnits units, or when a unit of huge lies past the
// units of the range.  O(kMaxSpanUnits).
[[nodiscard]] core::Option<SpanCensus> state_census(StatedCensusKey key, CommittedRange const& range,
                                                    SpanUnitSet huge) noexcept;

// The door of a test to a refused decommit (the fallbacks).  Its one
// definition is in fixy/os/DecommitRefusal.h, which the home row of
// utils/rule-table.txt names.  It makes the key only for a context that owns
// Test.
class DecommitRefusalDoor;

// The key of refuse_decommits and admit_decommits of a reservation.  The
// constructors are private, and the one friend is the door of a test above.
// The copy is private too, so a key that a caller keeps in a variable passes
// to no call.
class [[nodiscard]] DecommitRefusalKey final {
    friend class DecommitRefusalDoor;

    constexpr DecommitRefusalKey() noexcept {}
    constexpr DecommitRefusalKey(DecommitRefusalKey const&) noexcept {}

public:
    DecommitRefusalKey& operator=(DecommitRefusalKey const&) =
        delete("a key of a refused decommit serves one call: make the key in the call of the door");
};

// Whether the decommits of a reservation reach the kernel, or a test refuses
// each of them with no call (the fallbacks).
enum class DecommitAdmission : std::uint8_t {
    admitted,
    refused_by_test,
};

namespace detail {

// The edges of the map of a reservation that are still mapped (the refused unmaps), in
// pages of the host.  A map takes at most one period of 32 MiB less one page more than
// its range, so each count fits.
struct MapEdges final {
    // The pages before the first byte of the range.
    std::uint16_t head_pages = 0;
    // The pages after its last byte.
    std::uint16_t tail_pages = 0;

    [[nodiscard]] constexpr bool is_empty() const noexcept { return head_pages == 0 && tail_pages == 0; }
};

// The bytes of a reservation with the edges that are still mapped.
struct MappedBytes final {
    std::uint8_t* first = nullptr;
    ByteCount bytes{std::size_t{0}};
};

}  // namespace detail

// The owner of one range of address space (the reservation).
class [[nodiscard]] Reservation final {
public:
    Reservation(Reservation&& other) noexcept
        : identity_{other.identity_},
          first_{other.first_},
          bytes_{other.bytes_},
          page_bytes_{other.page_bytes_},
          edges_{other.edges_},
          alignment_{other.alignment_},
          access_{other.access_},
          decommit_admission_{other.decommit_admission_},
          padding_{other.padding_} {
        other.first_ = nullptr;
        other.bytes_ = 0;
    }

    Reservation(Reservation const&) = delete("two owners of one reservation would unmap it two times");
    Reservation& operator=(Reservation const&) = delete("two owners of one reservation would unmap it two times");
    Reservation&
    operator=(Reservation&&) = delete("a reservation owns one range for its life and takes no other range");

    // Unmaps the whole range with its edges, which resets its shadow in a build with
    // a sanitizer (the sanitizers).  A reservation that moved holds no range and
    // unmaps nothing, with no call.  A range whose unmap the kernel refuses waits for
    // a later end (the refused unmaps).
    ~Reservation() {
        if (first_ != nullptr) end_();
    }

    // Unmaps the whole range with its edges now, and the reservation then holds none.  The error
    // is the refusal of the kernel, and the reservation then keeps its range with
    // each byte and each access of it (the refused unmaps).  A reservation that
    // holds no range gives no error.  Complexity: one unmap of the range.
    [[nodiscard]] core::Result<core::Unit, Errno> try_unmap() noexcept;

    // The bytes of the range, a whole count of pages.
    [[nodiscard]] ByteCount size() const noexcept { return ByteCount{bytes_}; }

    // The unit of the ranges of the reservation: the bytes of one page of the
    // host.  It is 4 KiB on x86_64.  On aarch64 the auxiliary vector gives it,
    // and a process that cannot read the vector takes 64 KiB, a whole count
    // of each page size of aarch64.
    [[nodiscard]] ByteCount page_size() const noexcept { return ByteCount{page_bytes_}; }

    // The part of bytes at start, or none when start or bytes is not a whole
    // count of pages, when bytes is zero, or when the part does not lie inside
    // the range.  Complexity: O(1).
    [[nodiscard]] core::Option<ReservedRange> range(RangeStart start, ByteCount bytes) const noexcept;

    // The whole range.
    [[nodiscard]] ReservedRange whole() const noexcept;

    // The address of the first byte of a range, as a number: for a probe of
    // the kernel, such as a census of the nodes of the pages, and for the
    // address window of an allocator.  A range of a different reservation
    // ends the process.
    [[nodiscard]] std::uintptr_t address_of(ReservedRange const& range) const noexcept;

    // The bytes of a committed range.  Each byte reads zero until the owner
    // writes it, and again after a decommit with MADV_DONTNEED.  The View
    // borrows this reservation.  A range of a different reservation ends the
    // process.
    [[nodiscard]] core::View<std::uint8_t> bytes_of(CommittedRange const& range) & noexcept;
    void bytes_of(CommittedRange const&) && = delete("a View of a temporary reservation points into an unmapped range");

    // Gives the range read and write access (the calls).  A reservation of
    // reserve_read_write has that access already, and so has the one of a span
    // that the span source mapped, so its commit issues no call.
    [[nodiscard]] core::Result<CommittedRange, Errno> commit(ReservedRange const& range) noexcept;

    // Opens a range of a reservation of reserve_closed for each read and write
    // (the closed parts).  A reservation of reserve ends the process, because its
    // commit opens a range.  Complexity: one call.
    [[nodiscard]] core::Result<core::Unit, Errno> open_part(ReservedRange const& range) noexcept;

    // The part of bytes at start of a committed range, which has the access of
    // the range, so the door issues no call.  It gives none when start or
    // bytes is not a whole count of pages, when bytes is zero, or when the part
    // does not lie inside the range.  start counts from the first byte of the
    // reservation, as for range().  A range of a different reservation ends
    // the process.  Complexity: O(1).
    [[nodiscard]] core::Option<CommittedRange> part_of(CommittedRange const& range, RangeStart start,
                                                       ByteCount bytes) const noexcept;

    // Gives the frames of the range back to the kernel, and gives the kind
    // that ran, or the refusal of the kernel (the fallbacks).  The kind
    // dont_need_locked asks for dont_need.  While a test refuses the
    // decommits of this reservation, each one gives the refusal einval with
    // no call, and the range keeps its frames and its bytes.
    [[nodiscard]] core::Result<PurgeKind, DecommitRefusal> decommit(CommittedRange const& range,
                                                                    PurgeKind kind) noexcept;

    // True when the kernel has a frame for the first page of the range.  So a caller needs no size of a page.  A page that a
    // thread only read counts too, because it has the frame of zeros, and a page in the swap space does not.  A refused
    // question is true, so a caller that gives pages with no frame away keeps them.  Complexity: one call, which takes no
    // page fault.
    [[nodiscard]] bool holds_frame(CommittedRange const& range) const noexcept;

    // Gives the frames of each range back to the kernel, and gives the set of the
    // ranges that the kernel refused (the fallbacks).  Each page of a range that is
    // not in the set reads zero again.  A refused range keeps its access, and the
    // other ranges still go back.  A range of a different reservation ends the
    // process.  Complexity: one call, or at most two for each range.
    [[nodiscard]] DecommitRangeSet decommit_all(DecommitRanges const& ranges) noexcept;

    // Offers the frames of the range to the kernel, or gives its refusal (the offers).  The range keeps its
    // access.  While a test refuses the decommits of this reservation, each offer gives the refusal einval too.
    [[nodiscard]] core::Result<core::Unit, DecommitRefusal> offer(CommittedRange const& range) noexcept;

    // Offers the frames of each range to the kernel, and gives the set of the ranges that the kernel refused (the
    // offers, the fallbacks).  A range of a different reservation ends the process.  Complexity: one call, or at
    // most one for each range.
    [[nodiscard]] DecommitRangeSet offer_all(DecommitRanges const& ranges) noexcept;

    // Makes each later decommit of this reservation give the refusal einval
    // with no call, until admit_decommits (the fallbacks).  Only a test calls
    // it, with the key that the door of a test makes, so the path of a refused
    // decommit runs on a host whose kernel refuses none.  The state lives in
    // this reservation, and a move gives it to the target.
    void refuse_decommits(DecommitRefusalKey /*key*/) noexcept {
        decommit_admission_ = DecommitAdmission::refused_by_test;
    }

    // Lets the decommits of this reservation reach the kernel again.
    void admit_decommits(DecommitRefusalKey /*key*/) noexcept { decommit_admission_ = DecommitAdmission::admitted; }

    // Places the pages of the range, and gives the placement that the range
    // got (the fallbacks).  The unknown placement issues no call.  The policy is
    // the one for pages of the base size (the policy of one node).
    [[nodiscard]] Placement bind(ReservedRange const& range, Placement placement) noexcept;
    // The same for one node, in the form (the forms of a policy).  False when the kernel refuses the
    // bind, and the range then keeps the policy of the thread.
    [[nodiscard]] bool bind_to_node(ReservedRange const& range, NumaNodeId node, NodePolicyForm form) noexcept;

    // Asks for transparent huge pages in the range, whose placement the caller
    // gives.  For one node, the range also gets the policy for huge pages (the
    // policy of one node).
    [[nodiscard]] HugePageAdvice advise_huge(ReservedRange const& range, Placement placement) noexcept;

    // Asks for no transparent huge page in the range (MADV_NOHUGEPAGE).  The
    // huge pages that the range holds stay, and no later fault of the range
    // takes a huge page or enters compaction.
    [[nodiscard]] HugePageAdvice advise_no_huge(ReservedRange const& range) noexcept;

    // Lets each later fault of the range take a page of the base size near the
    // placement: MADV_NOHUGEPAGE, and then bind.  No such fault compacts, and
    // khugepaged does not collapse the range.  Gives the placement that the range
    // got.
    [[nodiscard]] Placement take_base_pages(ReservedRange const& range, Placement placement) noexcept;

    // Takes a huge page for each unit of 2 MiB of the range, where the node has a
    // free one, and lets each later fault take a page of the base size
    // (take_base_pages).  The door writes one zero into each unit under the advice
    // for huge pages, so the caller gives a range whose bytes read zero.  A unit
    // with no free huge page gets one page of the base size there, and only that
    // page can lie on another node (the policy of one node).
    //
    // The fault of a unit can run compaction and reclaim on the calling thread,
    // so the door takes the tag Block.  A kernel before 6.10 holds the mmap lock of
    // the process for reading in each of these faults.  A host whose base page is
    // larger than 4 KiB gets no advice, because a unit is no huge page there.  A
    // range that is not whole units at an address of a unit ends the process.
    // Complexity: one write for each unit, and at most four calls.
    [[nodiscard]] Placement take_huge_units(core::Block block, CommittedRange const& range,
                                            Placement placement) noexcept;

    // Asks the kernel to give a child of fork() zero pages for the range
    // (MADV_WIPEONFORK, Linux 4.14).  The error is the error of the kernel,
    // such as einval for a range that is no private anonymous mapping.
    [[nodiscard]] core::Result<core::Unit, Errno> advise_wipe_on_fork(ReservedRange const& range) noexcept;

    // The census of a committed range of whole 2 MiB units (the spans), by
    // PAGEMAP_SCAN with PAGE_IS_HUGE on /proc/self/pagemap.  A range that is
    // not whole units at an address of a unit, or that holds more than
    // kMaxSpanUnits units, gives einval.  The census takes the proof that the
    // kernel has PAGEMAP_SCAN, Linux 6.7 (the row pagemap_scan of
    // foundation/os/KernelFloor.h), so a call on an older kernel does not
    // compile.  The census reads no smaps there: the smaps file holds a
    // record of each mapping of the process, so its size has no bound, and a
    // read of one record would take a buffer of no bound.  The census opens
    // the named file own_pagemap of foundation/os/ProcessPath.h beneath the
    // proc root of roots, so it takes the tags IO and Block.  The open names
    // self at each census, so a census after a fork reads the map of its own
    // process.  Complexity: one open, one ioctl and one close.
    [[nodiscard]] core::Result<SpanCensus, Errno> census(core::IO io, core::Block block, RootSetRef const& roots,
                                                         CommittedRange const& range,
                                                         FlagAdmitted<KernelFlag::pagemap_scan> const& scan) noexcept;

    // Makes huge pages of each whole huge page of the range before the call
    // returns.  A range with no whole huge page gets the base pages and
    // issues no call.
    [[nodiscard]] PageKind collapse(CommittedRange const& range) noexcept;

    // Faults in each page of the range for a write, and changes no byte.  The
    // answers: kernel, touched on a kernel below 5.14 (the fallbacks), or the
    // Errno of a refusal of a kernel that knows the advice.
    [[nodiscard]] core::Result<PopulateKind, Errno> populate(CommittedRange const& range) noexcept;

    // The same fault in with MADV_POPULATE_WRITE only, and the door writes no
    // page.  Another thread can then write the range with plain stores at the
    // same time, because only the kernel touches the pages, and it writes no
    // byte that the process wrote.  The populate above touches each page with
    // an atomic or below 5.14, and such a touch races a plain store of
    // another thread.  The answers:
    //   kernel     the kernel faulted in each page
    //   deferred   the kernel is older than 5.14, so it does not know the
    //              advice and gives einval.  The pages fault in at their
    //              first touch
    //   an Errno   each other refusal, such as enomem, efault, or einval of a
    //              kernel that knows the advice, as for a range that the
    //              process cannot write.  The caller counts it apart from the
    //              kernel floor
    [[nodiscard]] core::Result<PopulateKind, Errno> populate_by_kernel(CommittedRange const& range) noexcept;

    // The node of the first page of the range, by move_pages with no target
    // node, which moves no page.  A page with no frame gives the error of the
    // kernel for that page, such as enoent.  A node at or past kMaxNumaNodes
    // of foundation/os/NumaNode.h gives eoverflow.
    [[nodiscard]] core::Result<NumaNodeId, Errno> node_of_first_page(CommittedRange const& range) noexcept;

    // Grows the whole reservation to bytes, rounded up to a whole count of
    // pages, and keeps the bytes and the access of each page.  The new pages
    // take the access of the map: read and write when each page of the
    // reservation is committed, and no access when none is.  A reservation of
    // two kinds of access gives efault, and a smaller count gives einval.  So
    // does a reservation that holds no range.
    // The first byte can move, and a reservation of the alignment of a huge
    // page keeps its alignment.  A refusal leaves the reservation as it was, and
    // it ends no map of another thread (src/foundation/os/PlaceMark.h).  While the
    // kernel refuses the unmap of an edge, of the reservation or of its new place,
    // the grow gives enomem.
    // Complexity: one move of the page table entries, and no copy of a byte.  A
    // move to an aligned place also takes one page fault.
    [[nodiscard]] core::Result<core::Unit, Errno> grow(ByteCount bytes) noexcept;

    // True when one mapping of the kernel holds the whole range.  Two ranges with different policies, a move of pages, and
    // an advice or a lock of the program on a part of its block each cut a mapping.  Complexity: one call.
    [[nodiscard]] bool lies_in_one_mapping(CommittedRange const& range) const noexcept;

    // Moves each page of a range of the source into a range of this reservation with the same count of bytes, and copies
    // no byte.  Then the range of the source has no page and reads zero, and both ranges stay mapped.  The pages of the
    // target get the memory policy and the advice of the source.
    // A refusal leaves the source as it was.  The target then reads zero, or it holds its bytes of before, but its first
    // word reads zero in each case.  The kernel can have ended the map of the target before the refusal, so the door then
    // maps the target again.  When the kernel refuses that too, a map of another thread could come into the reservation, so
    // the process ends.
    // The answer is einval on a kernel below 5.7, and for a source that the process locked in memory: up to some kernels,
    // the move ends the lock of the whole map of the source.
    // The answer is efault for a source in more than one mapping (lies_in_one_mapping).  Up to Linux 6.16, the kernel ends
    // the map of the target before it refuses such a move, and a later one can stop after a part of the pages.
    // The answer is enomem in the three states where the kernel can end the map of the target and then refuse each new map.
    // Two are a limit of the address space and a limit of the data, which the process can set below its size.  The third one
    // is a host with a limit of all commits, where a different process can take the committed bytes of the target in
    // between.  The door asks for the first two itself, and the caller gives the third one (read_host_commit), which is one
    // for the whole host and seldom changes.
    // The door looks for each of these answers before it writes anything, so both ranges keep their bytes then.
    // The target becomes a map of its own, so the process has at most two more maps for each move.  Two moves whose
    // sources and targets lie beside each other in the same order share one map.
    // Complexity: five calls and one page fault.  Two ranges at whole counts of 2 MiB move one entry of the page tables for
    // each 2 MiB, also when they hold pages of 4 KiB.
    [[nodiscard]] core::Result<core::Unit, Errno> move_pages_from(Reservation const& source, CommittedRange const& from,
                                                                  CommittedRange const& to, HostCommit host) noexcept;

private:
    friend struct detail::PageSourceDoor;
    // The span source commits each span that it maps whole.
    friend class BookedSpanDoor;

    // The reservation of a map with no edge.  The door writes an edge that stayed after it.
    Reservation(std::uint8_t* first, std::size_t bytes, std::size_t page_bytes, ReserveAlignment alignment,
                ReserveAccess access) noexcept
        : identity_{core::mint_identity()},
          first_{first},
          bytes_{bytes},
          page_bytes_{page_bytes},
          alignment_{alignment},
          access_{access} {}

    // Unmaps each edge that is still mapped.  The error is enomem while the kernel
    // refuses one, and that edge then stays with the reservation (the refused
    // unmaps).  Complexity: one call for each edge.
    [[nodiscard, gnu::cold]] core::Result<core::Unit, Errno> give_edges_back_() noexcept;

    // The range and its edges, which one call unmaps.
    [[nodiscard]] detail::MappedBytes mapped_() const noexcept;

    // The end of a reservation that holds a range.
    void end_() noexcept;

    // Gives the whole range read and write access, and keeps that fact, so each later commit issues
    // no call.  The caller is the one user of the reservation in that time: no thread door takes a
    // reference to a Reservation, which is not Shareable.  Complexity: one call.
    [[nodiscard]] core::Result<CommittedRange, Errno> commit_whole_() noexcept;

    // For a fresh reservation of a process that can lock its maps: no page gets a frame before its first touch, and that
    // touch then locks the page (the closed parts).  Complexity: one call, and three for a locked map.
    [[nodiscard, gnu::cold]] core::Result<core::Unit, Errno> lock_at_touch_() noexcept;

    // A range of this reservation at offset of bytes.
    [[nodiscard]] ReservedRange range_at_(std::size_t offset, std::size_t bytes) const noexcept;

    // The first byte of a range of this reservation.  A range of a different
    // reservation, of an ended one, or of the place that a grow left ends the
    // process.
    [[nodiscard]] std::uint8_t* first_of_(ReservedRange const& range) const noexcept;
    [[nodiscard]] std::uint8_t* first_of_(CommittedRange const& range) const noexcept;

    // The Identity of the reservation, which no other reservation of the
    // process has (the ranges).  A move gives it to the target.
    core::Identity identity_;
    std::uint8_t* first_ = nullptr;
    std::size_t bytes_ = 0;
    std::size_t page_bytes_ = 0;
    // The edges of a reservation that holds a range.  They and the four bytes after them are one
    // word, so a move copies them with one load.
    detail::MapEdges edges_{};
    ReserveAlignment alignment_ = ReserveAlignment::page;
    ReserveAccess access_ = ReserveAccess::none;
    DecommitAdmission decommit_admission_ = DecommitAdmission::admitted;
    std::uint8_t padding_ = 0;
};

// The reservations of the ranges of one decommit_each, which the caller keeps.  owners(place, use)
// calls use with the reservation of the range at the place of the list.
using DecommitUse = core::CallRef<void(Reservation&) noexcept>;
using DecommitOwners = core::CallRef<void(std::size_t, DecommitUse const&) noexcept>;

// The decommit_all for ranges of more than one reservation.  The door compares each range with
// its own reservation, as each door of a reservation does.  It asks for each reservation one time
// before the call, and one time more for a range that the call did not give back.  A range with
// no reservation at that second time is in the set.  Each reservation of the list lives until the
// door returns, because the door cannot see a map that came in the place of one.  decommit_all is
// this door with one reservation.  Complexity: as decommit_all.
[[nodiscard]] DecommitRangeSet decommit_each(DecommitRanges const& ranges, DecommitOwners const& owners) noexcept;

inline DecommitRangeSet Reservation::decommit_all(DecommitRanges const& ranges) noexcept {
    auto owner = [this](std::size_t /*place*/, DecommitUse const& use) noexcept { use(*this); };
    return decommit_each(ranges, DecommitOwners{owner});
}

// Reserves bytes of address space at the alignment (the reservation).
[[nodiscard]] core::Result<Reservation, Errno> reserve(ByteCount bytes, ReserveAlignment alignment) noexcept;

// The same reserve, whose commit the kernel counts against the memory and the
// swap of the host (the reservation).
[[nodiscard]] core::Result<Reservation, Errno> reserve_counted(ByteCount bytes, ReserveAlignment alignment) noexcept;

// The same reserve, mapped for reads and writes at once.  A commit of its
// range changes no access.
[[nodiscard]] core::Result<Reservation, Errno> reserve_read_write(ByteCount bytes, ReserveAlignment alignment) noexcept;

// The same reserve, whose owner opens each part with open_part before its first
// touch (the closed parts).  A commit of its range issues no call.
[[nodiscard]] core::Result<Reservation, Errno> reserve_closed(ByteCount bytes, ReserveAlignment alignment) noexcept;

// The same reserve, refused with enomem and with no call for a count of
// bytes above the cap.
[[nodiscard]] core::Result<Reservation, Errno> reserve(ByteCount bytes, ReserveAlignment alignment,
                                                       ReserveCap cap) noexcept;

// The node of the CPU of the calling thread at the call.  The thread can
// move to another CPU at once after the call.  A node at or past
// kMaxNumaNodes gives eoverflow.
[[nodiscard]] core::Result<NumaNodeId, Errno> current_node() noexcept;

// The node of the page that holds the first byte of the run, by move_pages with no target
// node, which moves no page.  The answer is a fact of that one page and of the moment of the
// call, because the kernel can move a page later.  A page with no frame gives the error of the
// kernel for it, such as enoent, and a run of no byte gives einval.  A node at or past
// kMaxNumaNodes gives eoverflow.  A caller that asks for near memory takes each error as the
// answer that the run is not near.
[[nodiscard]] core::Result<NumaNodeId, Errno> node_of_first_page(core::View<std::uint8_t const> run) noexcept;

// The memory and the swap of the host together, or none when the kernel refuses
// the read.  Under vm.overcommit_memory=0, the kernel refuses each single commit
// of more bytes, whatever the process unmaps.  Complexity: one system call.
[[nodiscard]] core::Option<ByteCount> read_host_memory() noexcept;

// The bytes of a page of the host, the unit of each range of the door: 4 KiB on x86_64, and
// 4 KiB, 16 KiB or 64 KiB on aarch64.  A host that does not tell its page gives 64 KiB, a whole
// count of each of the three.
[[nodiscard]] ByteCount host_page_bytes() noexcept;

// True when the kernel admits a map and a commit of the bytes, rounded up to a
// whole count of pages, beside each map that the process has at the call.  The door
// asks with a map of its own at the next place of a span, and it unmaps the map
// before it returns.  It touches no page, so no byte takes a frame.  No caller gets
// the address, and the kernel gives the range to no other thread while the map
// stands, so no other code can hold a place in it.  A take of another thread that the
// kernel refuses in that time is a refused take like each other one.
//
// The first page and the last page of the map stay with no access (the refused
// unmaps), so the answer can be true for two pages more than the kernel commits.  The
// answer is a fact of its time: another thread can map or unmap after it.  Complexity:
// at most five system calls.
[[nodiscard]] bool admits_commit(ByteCount bytes) noexcept;

// The arm of a booking (book_span).
enum class BookingArm : std::uint8_t {
    // Step 2 and then steps 3 to 5: a store in each unit under MADV_HUGEPAGE,
    // and then the base pages.
    huge_units,
    // Steps 3 to 5: the base pages alone.
    base_pages,
};

// The bytes of the base page with which a unit of 2 MiB is one huge page: a
// huge page maps one page of page table entries of 8 bytes.  A base page of
// 16 KiB or 64 KiB gives a huge page of 32 MiB or 512 MiB.
inline constexpr std::size_t kHugeUnitPageBytes = std::size_t{4} << 10;

// The proofs of the floor that a booking needs (book_span): the fault of a
// unit runs under the lock of its own mapping (per_vma_anonymous_fault, Linux
// 6.10), and the kernel gives the census of a span (pagemap_scan, Linux 6.7).
// The broker of huge pages holds the proofs that it was minted with.
class BookingFloor final {
public:
    constexpr BookingFloor(FlagAdmitted<KernelFlag::per_vma_anonymous_fault> fault,
                           FlagAdmitted<KernelFlag::pagemap_scan> census) noexcept
        : fault_{fault}, census_{census} {}

    [[nodiscard]] constexpr FlagAdmitted<KernelFlag::per_vma_anonymous_fault> fault() const noexcept { return fault_; }
    [[nodiscard]] constexpr FlagAdmitted<KernelFlag::pagemap_scan> census() const noexcept { return census_; }

private:
    FlagAdmitted<KernelFlag::per_vma_anonymous_fault> fault_;
    FlagAdmitted<KernelFlag::pagemap_scan> census_;
};

// The proofs of the floor of a booking on the release RUNNING, or none where
// the release lacks one of the two rows.  A caller of the process passes
// running_kernel().  Complexity: two judges of a row.
[[nodiscard]] constexpr core::Option<BookingFloor> booking_floor_of(KernelVersion running) noexcept {
    using Floor = core::Option<BookingFloor>;
    return mint_flag_admitted<KernelFlag::per_vma_anonymous_fault>(running).match(
        [running](FlagAdmitted<KernelFlag::per_vma_anonymous_fault> fault) noexcept {
            return mint_flag_admitted<KernelFlag::pagemap_scan>(running).match(
                [fault](FlagAdmitted<KernelFlag::pagemap_scan> census) noexcept {
                    return Floor::some(BookingFloor{fault, census});
                },
                []() noexcept { return Floor{}; });
        },
        []() noexcept { return Floor{}; });
}

// The arm of a booking with base pages of PAGE_SIZE.  The proof of the fault
// under the lock of its own mapping lets a booking ask for huge pages, where
// a unit is one huge page.  With larger base pages, a fault under
// MADV_HUGEPAGE would compact far more than one unit.
[[nodiscard]] constexpr BookingArm
booking_arm_of(ByteCount page_size, FlagAdmitted<KernelFlag::per_vma_anonymous_fault> const& /*fault*/) noexcept {
    bool const is_unit_one_huge_page = page_size.raw() == kHugeUnitPageBytes;
    return is_unit_one_huge_page ? BookingArm::huge_units : BookingArm::base_pages;
}

// A span that a booking made (book_span): its reservation, the committed
// range of the whole reservation, the placement that the bind gave, and the
// census of the range.  Only the door makes one, so each BookedSpan holds a
// span that a booking populated and advised MADV_NOHUGEPAGE.  The census is
// the error of the census where it failed, such as an open of
// /proc/self/pagemap that the kernel refused.  The bind gives the unknown
// placement where the kernel refused it (the fallbacks).
class [[nodiscard]] BookedSpan final {
public:
    BookedSpan(BookedSpan&&) noexcept = default;
    BookedSpan(BookedSpan const&) = delete("a span has one owner, because its reservation unmaps it");
    BookedSpan& operator=(BookedSpan const&) = delete("a span has one owner, because its reservation unmaps it");
    BookedSpan& operator=(BookedSpan&&) = delete("a booked span owns one span for its life and takes no other span");
    ~BookedSpan() = default;

    // The bytes of the span.  The View borrows this booked span.
    [[nodiscard]] core::View<std::uint8_t> bytes() & noexcept { return reservation_.bytes_of(range_); }
    void bytes() && = delete("a View of a temporary booked span points into an unmapped range");

    // The address of the first byte of the span, as a number, for a probe of
    // the kernel.
    [[nodiscard]] std::uintptr_t address() const noexcept { return reservation_.address_of(range_.reserved()); }

    // The bytes of one page of the host, as the reservation gives them.
    [[nodiscard]] ByteCount page_size() const noexcept { return reservation_.page_size(); }

    // The committed range of the whole reservation.
    [[nodiscard]] CommittedRange range() const noexcept { return range_; }

    // The placement that the bind gave.
    [[nodiscard]] Placement placement() const noexcept { return placement_; }

    // The census of the range, or the error of the census.
    [[nodiscard]] core::Result<SpanCensus, Errno> census() const noexcept { return census_; }

private:
    friend struct detail::PageSourceDoor;
    // The feed of a broker moves the reservation of an admitted span into a
    // record of the span source, which then owns the span.
    friend class BookedSpanDoor;

    BookedSpan(Reservation&& reservation, CommittedRange const& range, Placement placement,
               core::Result<SpanCensus, Errno>&& census) noexcept
        : reservation_{static_cast<Reservation&&>(reservation)},
          range_{range},
          placement_{placement},
          census_{static_cast<core::Result<SpanCensus, Errno>&&>(census)} {}

    Reservation reservation_;
    CommittedRange range_;
    Placement placement_{};
    core::Result<SpanCensus, Errno> census_;
};

// The door to the key of a booking.  This layer is below the broker of huge
// pages, so the class has no definition here.  Its one definition is in
// fixy/concurrent/HugePageBroker.h, which the home row of
// utils/rule-table.txt names.  It makes the key for the broker, which books
// inside the headroom of its cgroup, and for a test.
class BookingDoor;

// The key of book_span.  The constructors are private, and the one friend is
// the door above.  The copy is private too, so a key that a caller keeps in a
// variable passes to no call.  A booking compacts on its thread and can pass
// the memory.max of the cgroup, so a thread that books by accident could end
// the process or stall the record of an op.
class [[nodiscard]] BookingKey final {
    friend class BookingDoor;

    constexpr BookingKey() noexcept {}
    constexpr BookingKey(BookingKey const&) noexcept {}

public:
    BookingKey& operator=(BookingKey const&) = delete("a key of a booking serves one call: make the key in the call");
};

// Books a span of units whole 2 MiB units at the alignment of a unit, with
// huge pages where the host gives them (the spans):
//   1. reserve the span, bind it to the placement, and commit it
//   2. take_huge_units: advise MADV_HUGEPAGE, and write one byte of each unit, so each fault
//      takes a huge page under the lock of the mapping of the span alone, and
//      its compaction runs on the calling thread and holds no lock of another
//      thread.  The booking takes the proof of that lock (BookingFloor), and
//      it skips this step where booking_arm_of gives base_pages: with base
//      pages larger than 4 KiB a unit is no huge page.
//   3. advise MADV_NOHUGEPAGE, also when step 2 did not run, so no store of
//      step 4 and no later fault of the span compacts, and khugepaged does not
//      collapse the span
//   4. write one byte of each page of the base size, so each page that the
//      faults left gets a frame.  A populate would hold the mmap lock of the
//      process until its last page, and each thread that maps would wait.  A
//      populate of one unit at a time holds the lock for about 1 ms in each
//      call, and a run of the calls slowed a thread that maps about 12 times.
//   5. take the census
// Each byte of the span reads zero.  A unit that got no huge page holds pages
// of the base size, and the span is still whole and populated.  A page that
// the kernel cannot give ends like each fault of the process, by the rule of
// the kernel for no memory.  At the memory.max of a cgroup that rule is the
// OOM killer of the cgroup, for a store and for a populate alike, so only a
// booking inside the headroom of the cgroup is safe from it.  The calling
// thread pays each compaction, so a thread that records or replays never calls
// it.  A refused reserve or commit gives its error.  The booking maps memory,
// can wait in a fault, and reads a file beneath the proc root of roots for
// the census, so it takes the tags Alloc, IO and Block, a borrow of a root
// set, the key of a booking and the proofs of its floor.  Complexity: one
// write for each page of the base size, and one census.
[[nodiscard]] core::Result<BookedSpan, Errno> book_span(BookingKey key, core::Alloc, core::IO, core::Block,
                                                        RootSetRef const& roots, BookingFloor const& floor,
                                                        SpanUnits units, Placement placement) noexcept;

// A region that a child of fork() reads as zeros (MADV_WIPEONFORK): a private
// map of memory with no file, for reads and writes, of whole pages, that its
// owner holds for its life.  State in it, such as the slots of a stash and the
// words of a demand, reads empty in a child at no cost: the kernel gives the
// child fresh zero pages, and no hook of a fork runs.  The parent keeps its
// bytes.  Only map_wipe_on_fork_region makes one.
class [[nodiscard]] WipeOnForkRegion final {
public:
    WipeOnForkRegion(WipeOnForkRegion&&) noexcept = default;
    WipeOnForkRegion(WipeOnForkRegion const&) = delete("a region has one owner, because its reservation unmaps it");
    WipeOnForkRegion&
    operator=(WipeOnForkRegion const&) = delete("a region has one owner, because its reservation unmaps it");
    WipeOnForkRegion&
    operator=(WipeOnForkRegion&&) = delete("a region owns one map for its life and takes no other map");
    ~WipeOnForkRegion() = default;

    // The bytes of the region.  The View borrows this region.
    [[nodiscard]] core::View<std::uint8_t> bytes() & noexcept { return reservation_.bytes_of(range_); }
    void bytes() && = delete("a View of a temporary region points into an unmapped range");

    // The count of the bytes, a whole count of pages.
    [[nodiscard]] ByteCount size() const noexcept { return range_.size(); }

private:
    friend struct detail::PageSourceDoor;

    WipeOnForkRegion(Reservation&& reservation, CommittedRange const& range) noexcept
        : reservation_{static_cast<Reservation&&>(reservation)}, range_{range} {}

    Reservation reservation_;
    CommittedRange range_;
};

// Maps a region of bytes, rounded up to whole pages, for reads and writes, and
// advises MADV_WIPEONFORK (the wipe on fork).  A refused map gives its error.
// A refused advice gives its error and unmaps the region, so no region of
// this type keeps its bytes in a child.  The map takes the tag Alloc.
// Complexity: two system calls.
[[nodiscard]] core::Result<WipeOnForkRegion, Errno> map_wipe_on_fork_region(core::Alloc, ByteCount bytes) noexcept;

// The clock CLOCK_MONOTONIC, in nanoseconds.
struct MonotonicClockTag final {};

// A time of CLOCK_MONOTONIC in nanoseconds.
using MonotonicStamp = ::foundation::core::Stamp<MonotonicClockTag, std::uint64_t>;

// A span of time in nanoseconds, such as the age of a released span or a
// decay time.
using Nanoseconds = ::foundation::core::Quantity<::foundation::core::unit::Nanosecond, std::uint64_t>;

// The nanoseconds from earlier to now, or none when earlier is later, such as
// a stamp of a clock that a test stepped back.  Complexity: one compare.
[[nodiscard]] constexpr core::Option<Nanoseconds> nanoseconds_since(MonotonicStamp now,
                                                                    MonotonicStamp earlier) noexcept {
    return now.steps_since(earlier).match(
        [](std::uint64_t steps) noexcept { return core::Option<Nanoseconds>::some(Nanoseconds{steps}); },
        []() noexcept { return core::Option<Nanoseconds>{core::none}; });
}

// The time of CLOCK_MONOTONIC, for the age of a released span of
// foundation/alloc/SpanCache.h.  The read goes through the vDSO door
// (read_kernel_clock of foundation/os/Vdso.h), which costs no system call.
// Before the start-up hook of the vDSO, and in a process with no vDSO clock,
// the door asks the kernel through the system call.  A kernel that refuses
// the read gives the stamp zero.
[[nodiscard]] MonotonicStamp monotonic_nanoseconds() noexcept;

// The key of a sleep in the allocator, which runs below each context, so no
// context can give the keys of the sleep of fixy/os/Time.h.  The turn of a refused
// take makes one, after a system call that the kernel refused.  The wait for a page
// that the purger gives back makes one, while that call runs.  So no other code can
// block its thread with no effect in its type.
class RefusalSleepKey final {
    friend class ::foundation::alloc::detail::RefusalTurn;
    friend class ::foundation::alloc::detail::RunBoxWait;

    constexpr RefusalSleepKey() noexcept = default;

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Takes the calling thread off its CPU for about the duration, for the holder of
// the key.  The kernel adds its timer slack.  The error tells that the sleep ended
// early: eintr for a signal, or the refusal of the call.  A caller that polls a
// word reads its word and its clock again after each end.  Complexity: one system
// call.
[[nodiscard]] core::Result<core::Unit, Errno> sleep_for(RefusalSleepKey key, Nanoseconds duration) noexcept;

}  // namespace foundation::os
