#pragma once

// The memory helper: the one thread that the allocator starts for the process, which gives free
// memory back to the kernel when no pipeline of the program does it.
//
//   set_memory_helper(ctx, setting)   lets the helper start, or ends it and starts none
//   has_memory_helper()               true while the helper runs
//   memory_helper_counts()            the starts and the refused starts of the process, whether its first
//                                     thread ended, and its cores
//   set_memory_helper_decay(ctx, decay)
//                                     the decay time of the later helpers, for a test
//
// Setting
//   The setting is MemoryHelper::automatic from the start of the process.  Each page that such a helper returned
//   and that the program needs again costs 3.6 us, and the budget keeps that at one part in 1,000 of the time or
//   less.  The program must pay nothing else, so three facts decide the start:
//     - The process can use two cores or more.  With one core, the CPU time of the helper comes from the threads
//       of the program.
//     - The base started a thread in the process before, such as a thread of a Vigil.  With the first start of a
//       thread, the C library leaves its fast paths for the life of the process, so the helper is never that first
//       one (has_started_thread of fixy/os/RawThread.h).  The base does not see a thread that other code starts, so
//       a program with only such threads has no helper.
//     - A take maps a span of kLargeMapBytes or more, and the allocator then holds kAutomaticStartBytes or more.
//       The start takes 0.2 to 0.3 ms there, and only such a take has a spread that is larger (the large maps of
//       foundation/alloc/HeldMemory.h).  So a program whose blocks are all smaller has no helper.
//   While the program works, the helper returns only what its budget pays for (fixy/os/ReturnBudget.h).  While the
//   program rests, it returns nothing, because the first step after the rest would pay for each page.  Only a hit of
//   the limit of a cgroup makes it return more (scarce memory).  In a cgroup with a limit, it offers a small amount
//   before that (ready pages).
//   With MemoryHelper::on, the program asks for its free memory back.  The helper then starts past
//   kHelperStartBytes in each process, and it returns a whole generation in each turn.
//   The start step memory_helper of foundation/StartOrder.h arms the first start before main, or while
//   dlopen loads the library.  Each link of the library fixy takes the step (CMakeLists.txt), so each
//   program and each shared library that links fixy has the helper.  A program that links only foundation
//   has none, because that layer starts no thread.
//   MemoryHelper::off starts no helper and ends the one that runs, also before the first take of the program.
//   The vessel sets on and off for the values 1 and 0 of the variable CRUCIBLE_MEMORY_HELPER of a Python
//   program.
//
// Cores
//   A process has one core when its mask has one CPU, or when the CPU limit of its cgroup gives it less than
//   the time of two CPUs (the CPU limit of fixy/os/Cgroup.h).  The start step reads the mask of the process,
//   and the child hook of a fork reads the one of the child.  With one CPU there, no take starts an automatic
//   helper.
//   The CPU limit is a read of some small files, about 80 us for five levels of the cgroup, and no take makes
//   it.  The first automatic helper of the process reads the limit as its first step, one time for the process.
//   When the limit gives one core, the helper ends at once, and no take starts a next one.  So such a process
//   has one thread more for some hundred microseconds, and the count of the starts tells it.  Nobody joins that
//   thread before the program turns the helper off, so the address space of its stack stays in use until then.
//   set_memory_helper(ctx, MemoryHelper::automatic) makes that read on the thread of its caller only when a
//   helper of MemoryHelper::on runs and nothing made it before.
//   Nothing watches the cores after that.  A process that pins itself to one CPU after its start keeps the
//   answer, so it gets a helper, on the CPUs of its start.  Such a program turns the helper off.  The same
//   holds for a CPU limit that comes later.  A child of a pinned process has one core.
//   A process whose mask or CPU limit the kernel does not tell counts as one with two cores or more.
//
// Life
//   A take starts the helper, and which one depends on the setting.  With MemoryHelper::on, it is a take of a
//   chunk or of a span while the allocator holds more than kHelperStartBytes (foundation/alloc/HeldMemory.h).
//   The change to that setting starts the helper too, when the allocator holds more at that time, because a
//   program at rest makes no such take.  The helper sleeps for one decay time, and then it has a turn.  After two
//   turns that returned nothing, it sleeps for two decay times.  It ends when the allocator holds less than half
//   of the bytes that started it.  More live memory keeps the helper.
//   When the host refuses a start of MemoryHelper::on, it comes again after kHelperStartBytes more, or after a
//   quarter of the held bytes more when that is larger.  So the refused starts of a program that grows cost a
//   time that is small beside its takes.  A refused automatic start comes again at the next large map.
//
// Scarce memory
//   While memory is free, the helper gives few pages of a sleeping thread to the kernel, because the thread would
//   pay for them when it wakes.  In a cgroup with a limit, the kernel ends a program as soon as the use hits the
//   limit and no page can go, about one millisecond after that hit.  So the helper sleeps on the events of each
//   level of the cgroup (foundation/os/EventFiles.h), and the first hit wakes it, also when another program
//   takes the memory and each thread of this one sleeps.  After the start of this watch, the helper reads nothing in
//   a program with no limit.
//   The budget of the returns neither bounds nor counts the answer to a hit, and the answer has three parts:
//     - The free spans and the free chunks go back first, because no thread uses them.  A page that the program
//       never wrote counts too, so this part can end too early.  The next hit finds that shortage again.
//     - When they are not enough, the purger offers the free pages of the threads at rest to the kernel, as many
//       as detail::LimitMeter says (the visits of foundation/alloc/HeapState.h).
//     - The helper reads the pages of the level.  Before the first hit of a shortage, it gives 2 MiB without that
//       read, because the read can take a millisecond.
//   The thread that slept longest comes first, so the helper must know who sleeps.  With MemoryHelper::on, the flip
//   of each period tells it.  With MemoryHelper::automatic, no flip asks a heap before a hit, because a thread that
//   is asked walks its chunks and calls the kernel.  When a level of the cgroup has a limit, the helper tells the
//   heaps only that a period passed.  A thread then notes at its next slow path that it looked, in 195 instructions,
//   and gives nothing back.  With no limit, no hit can come, so the helper tells nothing and no thread pays for it.
//   The helper reads the limits one time, at the start of the watch.  A limit that comes later shows at its first hit,
//   and the helper tells each period from then on.
//   When the threads at rest do not give enough, the answer asks each heap at two flips, one directly after the
//   other.  Then a thread with no slow path between the two counts as one at rest, also when it works.  It loses no
//   byte, and its next use of a free page can take a page fault.  The same holds for a hit in the first period of
//   the watch, when the heaps heard of one period alone, and for the first hit of a limit that came after the start of
//   the watch.
//   On an EPYC 9754, the first page comes 0.9 ms after the wake of the helper when no thread is busy, and 1.2 ms
//   after it beside 200 busy threads.  The first 60,000 pages take 39 ms and 233 ms.  An answer interrupts the busy
//   threads: the p99 of 40 takes went from 10.8 to 12.4 us there, and the p50 stayed at 2.9 us.
//   The helper opens these files 10 ms after its start, which takes about 0.35 ms of its CPU time.  A hit before
//   that finds no answer.  A take does not wait for it, and a shorter program does not pay for it.
//   The first visit needs the barrier of the process (foundation/os/ProcessBarrier.h).  The kernel registers a
//   process with one thread at once, and one with more threads in a sleep of 16 to 310 ms, which nothing ends early,
//   also not the end of the process.  So the base registers it before its first thread, when a helper can start at
//   all: the setting is not off, and the process has two cores or more.  That takes about 20 us one time, and nothing
//   in each other program.  When other code started a thread before, or when the kernel does not tell the count of the
//   threads, the helper registers the process after its first period.  A hit before that gives the free spans and the
//   free chunks at once, and the first visit then waits for the registration.  At a hard limit with no swap, the
//   kernel can end the program in that wait.
//   A host with no limit has no such event, and a trigger on /proc/pressure/memory comes after the end of a
//   program there.  So a program on such a host offers no page of a sleeping thread.  The same holds on a
//   kernel that refuses a table of descriptors for one thread, in a build with ThreadSanitizer, and in a
//   program whose filter of system calls refuses the sleep on the files.  It also holds in a program that has
//   a message queue or a file of a network file system open at the start of the watch (the copies of the
//   program of foundation/os/EventFiles.h), and in one whose first thread no hook watches (the first thread).
//   While the pipeline of a Vigil runs, its publish stage is the purger of the host for its whole life, and it
//   takes one step in each decay time.  The steps of an answer come between two steps of that stage (the turn
//   of a step of fixy/os/ChunkPurger.h), and the stage does not hear of them.  The helper reads the limits, and
//   no other thread does.  So a program with a pipeline and no helper gives its pages back at the next step of
//   the stage, up to one decay time after the hit, and the kernel can end it before that.
//   Some programs that take memory at full speed at the same moment can use up the offered pages before the
//   next answer of the helper.  The kernel can then still end one of them, or this program.
//
// Ready pages
//   Programs that take memory at the same moment use up the pages of an answer faster than the helper offers them,
//   and the kernel waits for about one millisecond only.  So in a cgroup with a limit, 64 MiB of free pages stand
//   offered before the first hit (detail::LimitMeter::kReady).  After each period, the helper reads the pages of the
//   level of the process and offers the ones that are missing.  When the kernel took some at a hit, the answer to that
//   hit offers more.  The programs of one group count the same pages, so they keep one amount together.
//   While the whole program rests, its heaps can give nothing new.  So after three periods with no run of another
//   thread, no hit and no offer, the helper reads two clocks in a period and nothing else (detail::RestMeter).
//   Eight programs that took memory at the same moment ended this one in 19 of 36 runs with no ready page, and in one
//   of 36 runs with them.  Sixteen such programs can still end it.
//   The pages come from the threads that slept longest, and from the upper half of the heap of each one (the visits
//   of foundation/alloc/HeapState.h).  So a thread that wakes finds no offered page in its first takes.  With 8 MiB
//   in each heap, these are the first 400 and more.  A thread that uses its whole heap again pays 0.17 us for each
//   offered page, and 2 to 3 us for each one that the host took in between.  The offer also writes its marks into the
//   slab records, so they stand in the cache of the helper.  When a thread empties its bins after the rest, it fetches
//   them, which takes about 0.5 us.
//   The helper keeps no page ready in these cases:
//     - No level of the cgroup has a limit, up to the first hit of one that comes later.
//     - The level holds 64 MiB of file cache or more.  The kernel takes that cache first.
//     - The host gives each map huge pages, which is the mode "always" of transparent huge pages.  An offer of a part
//       of a huge page splits it.  The heaps never ask for huge pages themselves, so they have none in the other
//       modes.  The helper reads the mode only before an offer.
//
// Another purger
//   The helper claims the purger of the host only for the time of a step (one purger of
//   fixy/os/ChunkPurger.h), so a pipeline that starts later gets it.  While that purger lives, the helper
//   sleeps and looks for the claim each two decay times.  It then gives pages only for a limit, because the answer
//   to a hit and the ready pages need no claim.  So with MemoryHelper::on, the free memory of a program at rest
//   goes back within four decay times after the end of that purger, also when no thread takes memory then.
//
// Thread
//   The helper has no hook of its end, no alternate signal stack and no heap (the memory helper of
//   fixy/os/RawThread.h).  Its steps take no thread slot, because a slot registers such a hook.  It has the
//   scheduling policy of the thread that starts it, but SCHED_OTHER when that thread is a real-time one (the
//   scheduling policy of fixy/os/ThreadTasks.h).  It has the CPUs that the process had at its start, and in a
//   child of a fork the CPUs that the child had at the fork.  So a thread with a CPU of its own can start the
//   helper and does not share that CPU with it.
//   The CPU on which the starter runs at that time is not among them.  On CPUs with no load balancing, such as an
//   isolated partition, a new thread stays on the CPU of its starter, and its first 0.15 ms would stop the
//   program there.  So the helper moves away as its first step.  With one CPU, or when the host took each other
//   CPU away, the helper has the CPUs of its starter.
//   The helper blocks the signals of the program (the held signals of fixy/os/Signal.h).
//   In a program with more cores, a busy thread pays only for the flushes of the TLB, about 300 of them.  With 8
//   cores, a return of 512 MiB costs such a thread 0.23 ms in all, and 0.18 ms of that come without the helper too.
//   Its longest pause is 0.11 ms.
//   In a program with one core that asks for the helper, the CPU time of the return comes from the other threads:
//   83 ms in all, in pieces of about 2 ms.  While the host reclaims memory, a piece can take 25 to 39 ms.  The
//   helper has the weight of an ordinary thread, and for a turn the shortest slice that the scheduler gives, so each
//   piece is short.  A smaller weight would let a thread that has a lock of the kernel lose the CPU for a long time.
//   The helper sleeps with the slice of each other thread, and it answers a hit of a limit with that one.  The visit
//   of one heap takes longer than the shortest slice, and a late answer does not save the program (scarce memory).
//   Its stack has 1 MiB (kHelperStackBytes), because the helper touches at most 24 KiB of it.  The rest is for
//   the static thread storage of the program, which the C library puts into each stack.  OpenBLAS has 140 KiB of
//   it, and most libraries have less than 1 KiB.  When the storage does not fit, the start is refused.  A program
//   whose storage leaves less than the helper touches overflows the stack, as it does on each other thread.
//   The stack is smaller than a huge page, so no huge page backs it.
//
// Turn
//   The turn is a lock.  Only the thread that has it starts, stops and joins the helper, and only that thread
//   changes the start of foundation/alloc/HeldMemory.h.  Each of these functions takes the proof of the
//   turn, and so do the state of the thread and the handles.
//
// No wait of a take
//   A take waits for no other thread.  It does nothing when a different thread has the turn.  It also does not
//   wait for the exit of the last helper, which needs a CPU, and the thread of the take can have a higher
//   priority there.  So the take starts the next helper at once, and that helper joins the last one before
//   its first period.  The last one takes no more step then.  So at most two threads of the helper that nobody
//   joined live at one time, and at most one of them purges.
//   The helper takes the steps of a purger and serves no box (the wait of foundation/alloc/RunBox.h).  So a
//   slow heap makes its own calls beside it, and no take of a thread that works waits for a call of the helper.
//   One take can wait for the helper: the one of a thread at rest, while memory runs out (scarce memory) and while
//   the helper fills the ready pages.  The helper then offers the free pages of its heap to the kernel in its
//   place (the visits of foundation/alloc/HeapState.h).  When the thread wakes in the middle of that, its first
//   slow path waits for the walk of one chunk, and a take of a page of that call waits for its end.  The helper
//   has the scheduling policy of an ordinary thread.  So real-time threads that hold each CPU make the wait
//   longer, and nothing bounds it.  A take from a bin and a release into a bin never wait.
//
// Last look
//   A take can pass the limit while another thread has the turn.  The take then starts nothing.  So each
//   thread looks at the count one more time after it gave the turn, and it does the work of such a take.
//   A take and a look change one word, and its order closes the gap (the room of
//   foundation/alloc/HeldMemory.h).  When the look does not see the bytes of the take, the take comes after the
//   look.  It then finds the turn free, or it finds a later thread that looks too.
//   The helper does the same at its end.  It lets the takes start a helper, gives the turn, and looks.  When
//   the allocator is past the limit then, the helper stays.  So no take is lost between the last look of a
//   helper and its end.
//
// Fork
//   A child has only the thread that called fork, so it has no helper.  The child hook of the start step
//   sets the state, the turn and the counts back, and it arms the start again.  So a take of the child starts a
//   helper of its own as in each process.  With MemoryHelper::on, that is the first take of a chunk, of a span
//   or of a large block when the child holds more than kHelperStartBytes.
//   The C library keeps its slow paths in a child whose parent had threads, so a child of a parent with a thread
//   of the base meets the second fact of the setting.  The memory that the child has from its parent counts too,
//   also when the take maps nothing.  The hook starts no thread itself, because most children start a program.
//   The fork can come in the middle of a step, of a start or of a turn: no thread of the child has one, and the
//   allocator repairs a step that a fork stopped (the look of foundation/alloc/Purge.h).  The free spans that such
//   a step had in its hand are lost to the child (the fork of foundation/alloc/Spans.h).  The hook also frees the
//   claim of a purger whose thread the child does not have, and it ends a shortage of the parent.  A fork waits for
//   nothing, and the helper of the parent goes on.
//   A child whose parent never had a helper and set nothing needs none of this, so its hook writes nothing.  Each
//   first write of a child to a page copies the page.
//   ThreadSanitizer refuses a thread start in a child of a process with threads, so a child has no helper in
//   such a build.
//
// First thread
//   The C library ends a process at the end of its last thread, and the helper is a thread.  So the helper
//   does not outlive the first thread of the process.  When that thread ends with pthread_exit, its hook
//   (foundation/os/ThreadExit.h) ends the helper and waits for that end, which takes at most one step of the
//   purge.  The process has no helper from then on, and its free memory goes back only through a purger of
//   the program.  memory_helper_counts() tells it.
//   The hook needs the first thread, and a thread that loads the library with dlopen can be another one.
//   Then the helper itself looks at the state of the first thread in each period.  So a process whose last
//   threads end together lives on for at most two decay times, and the helper then runs its exit functions.
//   A look that finds no free descriptor or no memory changes nothing, and the next one comes after a decay
//   time.  A process with no /proc, or with one that it cannot read, gives no answer.  Such a helper ends at its
//   first look.
//   The exit functions write out what the program printed, through the descriptors of the program.  The watch of
//   the limits gives the helper a table of descriptors of its own, with none of them.  So a helper that looks at
//   the first thread itself watches no limit.
//
// End of the process
//   exit() waits for no helper, and it can end the process in the middle of a step.  Each object that a step
//   reads lives as long as the process and has no destructor that does work.  Each shared library that
//   links the base has the link option nodelete, so a dlclose leaves the code of the helper mapped.
//   ThreadSanitizer reports a thread that ended and that nobody joined, and the process then ends with an
//   error.  A helper that ended itself is such a thread until the next start.  So in such a build, exit() ends
//   the helper and joins it, and it waits for the end of a step.
//
// Limits
//   A process with a helper has two threads or more.  So unshare refuses a new user namespace, and setns refuses
//   a user, a mount and a time namespace.  A program that wants one turns the helper off before, and it can turn
//   it on again after.  Off returns when the kernel counts the thread no more.
//   os.fork of Python gives a DeprecationWarning in a process with two threads or more, since Python 3.12.  The
//   helper stays while the allocator holds memory, also after the end of the last Vigil, so the warning comes then
//   too.  PyTorch alone gives it after its first parallel operation, when it has more than one thread.
//   A take in a handler of a signal can start the helper, and pthread_create takes memory from the C library.
//   When the signal interrupted malloc on that thread, the start waits for a lock that the thread itself has, and
//   it never ends.  A program whose handlers take memory of the base turns the helper off.  Python runs its
//   handlers outside of the handler of the C library.
//   A helper takes 1 MiB of address space for its stack.  Under a limit of the address space (RLIMIT_AS), the
//   program can take that much less, and a start that finds no room is refused.  A program that needs the room
//   turns the helper off, and a Python program does it with CRUCIBLE_MEMORY_HELPER=0.
//   A fork that runs no handler of the C library, such as _Fork or a raw clone, runs no hook.  The words of
//   that child tell of a helper that it does not have, so it gets none.
//   A filter of system calls that ends the process at one of the calls below ends it at that call.  A program with
//   such a filter turns the helper off.  A filter that gives an error at clone3 and at clone refuses the start.
//
// System calls
//   The start, on the thread of the take: sched_getattr, rt_sigprocmask, getcpu on a host with no getcpu of the
//   vDSO, and the calls of pthread_create, which are mmap, madvise or mprotect, and clone3 or clone.
//   The thread at its start: set_robust_list and rseq of the C library, sched_setaffinity, rt_sigprocmask, prctl
//   for its name, and gettid.
//   Its read of the CPU limit, or the one of the thread that sets MemoryHelper::automatic: openat2 or openat,
//   read and close, for /proc/self/cgroup and one file for each level of the cgroup.
//   Its periods: futex, clock_gettime for the CPU time of the process, which no vDSO gives, and sched_getattr and
//   sched_setattr for the slice of a turn.
//   Its watch of the limits: fstatfs for each open number below 64, close_range, pipe2, epoll_create1, dup3,
//   epoll_ctl, gettid and membarrier, and openat2 or openat, read, pread and close for the files of each level of the
//   cgroup.  From then on, its periods take epoll_pwait2 in place of futex, and a hit takes pread and a read of
//   memory.stat.  With a limit, each period takes a read of memory.stat too, and one of the mode of the huge pages when
//   ready pages are missing.
//   Its steps: madvise, process_madvise, mmap and munmap, and membarrier for the visits of heaps at rest.
//   Its look at the first thread, only when another thread loaded the library: openat2 or openat, read and close.
//   Its end: futex, rt_sigprocmask, madvise, munmap and exit.
//   Off, on the thread of the caller: futex and sched_getattr.  For a helper with a watch, also the calls of its
//   wake, such as pidfd_open, pidfd_getfd, write and close (the wake of foundation/os/EventFiles.h).
//   The start step and the child hook of a fork: sched_getaffinity.
//
// This header is in the layer X3_os of utils/rule-table.txt.  src/fixy/os/MemoryHelper.cpp holds the
// bodies.

#include <fixy/os/Cgroup.h>
#include <fixy/os/Futex.h>
#include <fixy/os/ReturnBudget.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/StartOrder.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/EventFiles.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace fixy::pages {

// The held bytes past which a take starts the helper of MemoryHelper::on, and the ones below which it ends.
inline constexpr ::foundation::core::ByteCount kHelperStartBytes{std::size_t{10} << 20};
inline constexpr ::foundation::core::ByteCount kHelperEndBytes{std::size_t{5} << 20};
// The held bytes with which a large map starts the helper of MemoryHelper::automatic, and the ones below which it
// ends.
inline constexpr ::foundation::core::ByteCount kAutomaticStartBytes{std::size_t{256} << 20};
inline constexpr ::foundation::core::ByteCount kAutomaticEndBytes{std::size_t{128} << 20};

// The stack of the helper, with the static thread storage of the program (the thread).
inline constexpr ::foundation::core::ByteCount kHelperStackBytes{std::size_t{1} << 20};

// The setting of the memory helper (the setting).
//
// MemoryHelper::on lets the allocator start one thread when it holds more than 10 MiB.  The process
// then has more than one thread, so unshare and setns refuse a new user namespace.  MemoryHelper::off ends the
// thread and starts none.  Free memory then goes back only through a pipeline or a purger of the program.
// MemoryHelper::automatic, the setting of a program that states none, starts that thread at a take of 32 MiB or more,
// when the allocator holds 256 MiB, in a process with two threads and two cores or more.  The helper then costs at
// most one part in 1,000 of the time.
enum class MemoryHelper : std::uint32_t {
    off,
    on,
    automatic,
};

// The cores of the process for MemoryHelper::automatic (the cores).
enum class HelperCores : std::uint32_t {
    // The mask has two CPUs or more, and nothing needed the CPU limit yet.
    unread,
    one,
    two_or_more,
};

// The first thread of the process.  A process whose first thread ended has no helper (the first thread).
enum class FirstThread : std::uint32_t {
    lives,
    ended,
};

struct MemoryHelperCounts {
    std::uint64_t starts = 0;
    std::uint64_t refused_starts = 0;
    FirstThread first_thread = FirstThread::lives;
    HelperCores cores = HelperCores::unread;
};

// The state of the thread of the helper.
enum class MemoryHelperRun : std::uint32_t {
    // No thread.
    none,
    runs,
    // The thread is to end.
    stops,
    // The thread takes no more step.  It ends, or it goes back to runs after its last look.
    ended,
};

// The state of the helper and the handles of its threads.  Each thread can read the state and sleep on it.
// Each change, and each read of a handle, takes the proof of the turn.
class MemoryHelperThread final {
public:
    using TurnProof = ::foundation::alloc::MemoryHelperTurnProof;
    // The handle of a thread that nobody joined yet, or none.
    using Handle = ::foundation::core::Option<std::uint64_t>;

    constexpr MemoryHelperThread() noexcept = default;
    MemoryHelperThread(MemoryHelperThread const&) = delete("the process has one memory helper");
    MemoryHelperThread& operator=(MemoryHelperThread const&) = delete("the process has one memory helper");

    [[nodiscard]] MemoryHelperRun run() const noexcept { return run_.load_acquire(); }
    void set_run(TurnProof const& /*turn*/, MemoryHelperRun next) noexcept { run_.store_release(next); }

    // Sleeps while the state is expected, until a wake or the deadline.
    ::fixy::futex::WaitEnd sleep_while(::fixy::futex::FutexKey key, MemoryHelperRun expected,
                                       ::foundation::core::Option<::fixy::futex::Deadline> deadline) noexcept;
    void wake_sleepers(::fixy::futex::FutexKey key) const noexcept;

    // The thread of each state but none.
    [[nodiscard]] Handle present(TurnProof const& /*turn*/) const noexcept { return present_; }
    // The thread before it, until the present one joined it.
    [[nodiscard]] Handle last(TurnProof const& /*turn*/) const noexcept { return last_; }

    // A next thread started, and it has the present one to join.
    void keep_started(TurnProof const& /*turn*/, std::uint64_t handle) noexcept {
        last_ = present_;
        present_ = ::foundation::core::some(handle);
    }
    // The two ends of a handle, after the join of its thread.
    void drop_present(TurnProof const& /*turn*/) noexcept { present_ = Handle{}; }
    void drop_last(TurnProof const& /*turn*/) noexcept { last_ = Handle{}; }

    // A child of a fork has neither thread, so it joins none (the fork).
    void forget_threads(TurnProof const& turn) noexcept {
        drop_present(turn);
        drop_last(turn);
        set_run(turn, MemoryHelperRun::none);
    }

private:
    ::fixy::futex::StateWord<MemoryHelperRun> run_{MemoryHelperRun::none};
    Handle present_{};
    Handle last_{};
};

namespace detail {

// What the hits of the limit of one level mean, from the pages of the level at each hit (the pages of a level of
// fixy/os/Cgroup.h).  It reads no clock and no file.
//
//   - A level that keeps much file cache hits its limit all the time, and the kernel takes the cache back.  Then nothing
//     is short, and the level gets a pause, in which its hits wake nobody.  The first pause is the time in which a fast
//     thread takes half of the cache.  The next hit after a pause that finds as much cache gives a pause of four times
//     the length, up to kLongestPause.  When the cache shrinks, a program takes the memory, so the pause is short again.
//     A program that takes all of the cache inside of a long pause meets the limit with no answer.
//   - A level with little file cache is short at each hit.  The kernel then ends a program as soon as it finds no page to
//     take.  So the program keeps a reserve of offered pages in the level.  The reserve is two times as large when less
//     than half of it was left at the next hit, because the use then grows faster than the hits come.
//   - The read of the pages takes up to a millisecond, because the kernel adds the counts of each CPU, and the kernel can
//     end a program before that.  So the helper answers the first hit with kFirstAnswer, and then it reads.  Later it
//     reads first, because the last reading found file cache, or it made a reserve.
//   - A sleep with no hit ends the shortage and forgets the readings.  A sleep in a pause tells nothing.
//   - Between the hits, kReady of offered pages stand in the level (the ready pages).  A level with much file cache
//     needs none, because the kernel takes that cache first.
class LimitMeter final {
public:
    static constexpr std::uint64_t kAmpleCache = std::uint64_t{64} << 20;
    static constexpr std::uint64_t kFirstAnswer = std::uint64_t{2} << 20;
    // A thread that writes fresh pages takes the first reserve in about 130 ms.  In that time, the kernel tells about ten
    // hits.
    static constexpr std::uint64_t kFirstReserve = std::uint64_t{256} << 20;
    // With 32 MiB, eight programs that take memory at the same moment still ended this one in six of 20 runs, and with
    // 64 MiB in one of 36.
    static constexpr std::uint64_t kReady = std::uint64_t{64} << 20;
    // Ten minutes, so the readings of a level full of file cache cost less than the usual wakes of the helper.
    static constexpr std::uint64_t kLongestPause = 600000000000;

    // The bytes that a level lacks of kReady.
    [[nodiscard]] static constexpr std::uint64_t missing_ready(::fixy::cgroup::LevelPages pages) noexcept {
        if (pages.cache.raw() >= kAmpleCache) return 0;
        return ::foundation::core::saturating_sub(kReady, std::uint64_t{pages.offered.raw()});
    }

    // True when the helper has to offer pages before it reads the ones of the level.
    [[nodiscard]] constexpr bool has_to_answer_first() const noexcept { return !has_reading_; }

    // Takes a hit, and gives the bytes of offered pages that the kernel has to find in the level, or zero for a level
    // that is not short.
    [[nodiscard]] constexpr std::uint64_t note_hit(::fixy::cgroup::LevelPages pages) noexcept {
        std::uint64_t const cache = pages.cache.raw();
        if (cache < kAmpleCache) {
            bool const is_too_small = reserve_ != 0 && pages.offered.raw() < reserve_ / 2;
            if (is_too_small) reserve_ = ::foundation::core::saturating_add(reserve_, reserve_);
            if (reserve_ == 0) reserve_ = kFirstReserve;
            pause_ = 0;
            pause_left_ = 0;
        } else {
            // One thread that writes fresh pages of 4 KiB takes two bytes in a nanosecond on an EPYC 9754.
            std::uint64_t const time_to_half = cache / 4;
            bool const shrinks = cache < last_cache_ - last_cache_ / 4;
            std::uint64_t const longer = shrinks ? 0 : ::foundation::core::saturating_mul(pause_, std::uint64_t{4});
            pause_ = ::foundation::core::min(::foundation::core::max(longer, time_to_half), kLongestPause);
            pause_left_ = pause_;
            reserve_ = 0;
        }
        last_cache_ = cache;
        has_reading_ = true;
        return reserve_;
    }

    // Lets some nanoseconds of a sleep pass.
    constexpr void pass(std::uint64_t nanoseconds) noexcept {
        pause_left_ = ::foundation::core::saturating_sub(pause_left_, nanoseconds);
    }

    // Takes the end of a sleep with no hit.
    constexpr void note_quiet_sleep() noexcept {
        if (pause_left_ == 0) *this = LimitMeter{};
    }

    // The nanoseconds up to the end of the pause, or zero when a hit wakes the helper.
    [[nodiscard]] constexpr std::uint64_t pause_left() const noexcept { return pause_left_; }

private:
    std::uint64_t reserve_ = 0;
    std::uint64_t last_cache_ = 0;
    std::uint64_t pause_ = 0;
    std::uint64_t pause_left_ = 0;
    bool has_reading_ = false;
    std::uint8_t padding_[7]{};
};

// The periods in a row in which nothing changed the pages that the heaps can offer (the ready pages).  It reads no clock.
// A heap comes to rest some periods after the last look of its thread, so the count goes on for these periods.
class RestMeter final {
public:
    static constexpr std::uint32_t kPeriodsToSettle = 3;
    // The least CPU time of the other threads that counts as a change, in nanoseconds.  The helper reads the time of the
    // process and its own time one after the other, and that distance is less.  Shorter runs add up to a change.
    static constexpr std::uint64_t kLeastRun = 20000;

    // Takes the CPU time of the other threads of the process after a period.
    constexpr void pass_period(::foundation::os::Nanoseconds others) noexcept {
        if (::foundation::core::saturating_sub(others, others_).raw() >= kLeastRun) {
            others_ = others;
            note_change();
        } else {
            periods_ = ::foundation::core::min(kPeriodsToSettle, periods_ + 1);
        }
    }
    // Takes a hit of a limit, or an offer of the helper.
    constexpr void note_change() noexcept { periods_ = 0; }

    // True when the heaps have no page for the helper, up to the next change.
    [[nodiscard]] constexpr bool has_settled() const noexcept { return periods_ == kPeriodsToSettle; }

private:
    ::foundation::os::Nanoseconds others_{std::uint64_t{0}};
    std::uint32_t periods_ = 0;
    std::uint8_t padding_[4]{};
};

// The turn.  waited tells the owner that a thread sleeps on the word.
enum class HelperTurn : std::uint32_t {
    free,
    taken,
    waited,
};

// The word of the turn, which only the class of the turn reads and writes.
class HelperTurnWord final {
public:
    constexpr HelperTurnWord() noexcept = default;

private:
    friend class ::foundation::alloc::MemoryHelperTurn;

    ::fixy::futex::StateWord<HelperTurn> word_{HelperTurn::free};
};

// Who sees the end of the first thread (the first thread).
enum class FirstThreadWatch : std::uint32_t {
    hook,
    helper,
};

// The state of the helper of the process.
struct MemoryHelperCell {
    HelperTurnWord turn{};
    MemoryHelperThread thread{};
    ::fixy::futex::StateWord<MemoryHelper> setting{MemoryHelper::automatic};
    ::foundation::core::Atomic<HelperCores> cores{HelperCores::unread};
    // The way to wake a helper that sleeps on event files.  The helper writes it before its first such sleep and
    // clears it before its end.  Only a thread that has the turn and finds the helper running uses it.
    ::foundation::core::Atomic<::foundation::os::EventWaker> waker{};
    // The decay time in nanoseconds, or zero for kHostChunkDecay.
    ::foundation::core::Atomic<std::uint64_t> decay{std::uint64_t{0}};
    ::foundation::core::Atomic<std::uint64_t> starts{std::uint64_t{0}};
    ::foundation::core::Atomic<std::uint64_t> refused_starts{std::uint64_t{0}};
    ::foundation::core::Atomic<FirstThread> first_thread{FirstThread::lives};
    ::foundation::core::Atomic<FirstThreadWatch> watch{FirstThreadWatch::helper};
    // The thread id of the last helper that ran, or zero.
    ::foundation::core::Atomic<std::uint32_t> thread_id{std::uint32_t{0}};
    // One after the start step of the process ran.
    ::foundation::core::Atomic<std::uint32_t> is_prepared{std::uint32_t{0}};
    // The CPUs of the process.  The start step and the child hook of a fork write them, each one before it arms the
    // start, and nothing writes them after.
    ::foundation::algebra::lattices::AffinityMask cpus_of_process{};
    // The CPU on which the last starter ran at its start.
    ::foundation::core::Atomic<std::uint32_t> cpu_of_starter{std::uint32_t{0}};
    // Only the helper that runs reads and writes the budget, after it joined the last one.  The child hook of a fork
    // begins a new one.
    ReturnBudget budget{};
};

CRUCIBLE_PROCESS_WIDE inline constinit MemoryHelperCell memory_helper_cell{};

void set_memory_helper_(MemoryHelper setting, ::foundation::effects::cap::Nondet nondet) noexcept;

// True while a take may start a helper (the setting, the cores and the first thread).  Cores that nothing read count as
// two or more, because the helper reads them as its first step.  O(1).
[[nodiscard]] inline bool is_memory_helper_wanted_() noexcept {
    MemoryHelperCell const& cell = memory_helper_cell;
    MemoryHelper const setting = cell.setting.load_acquire();
    bool const is_permitted = setting == MemoryHelper::on
                           || (setting == MemoryHelper::automatic && cell.cores.load_acquire() != HelperCores::one);
    return is_permitted && cell.first_thread.load_acquire() == FirstThread::lives;
}

// The thread door (fixy/os/ThreadTasks.h) and the start of a helper of MemoryHelper::on call it on the thread of the
// starter, before the new thread (the barrier).  Before the first one, it registers the barrier of the process, when a
// helper can start later and the process has one thread.  A program with no start step has no helper, so it registers
// nothing.  The body stands in src/fixy/os/FirstThreadBarrier.cpp, which names no part of the start step, so the thread
// door does not bring the step into such a program.  The test door of fixy/os/ThreadBlock.h does not call it, because the
// model checker of test/model/ compiles that door with no helper.  Complexity: one load after the first start of a
// thread, and else at most two system calls, or three where a filter refuses the question for one thread.
void prepare_first_thread_() noexcept;

// The start step memory_helper of foundation/StartOrder.h (the setting).  The attribute stands on this first
// declaration, because GCC drops the priority of an attribute on a later one.  CMakeLists.txt gives the name of
// the step to each link of fixy.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::memory_helper))]] void
prepare_memory_helper_at_start_() noexcept;

}  // namespace detail

// A context that sets the helper: it can start a thread and wait for its end, and it can read the clock for
// the sleeps of that wait.
template <class Ctx>
concept CtxSetsMemoryHelper = ::fixy::thread::CtxStartsThreads<Ctx> && ::fixy::futex::CtxMayUseFutex<Ctx>
                           && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Nondet>;

// Changes the setting of the process.  The call waits for the turn.  With off, it also waits for the end of a
// step of the purge that runs, and for the exit of the thread, until the kernel counts it no more.  It sleeps in
// that time, so also a real-time thread lets the helper end.  When the host refuses each way to wake a helper that
// sleeps on files (the wake of foundation/os/EventFiles.h), the call waits for the end of that sleep, at most two
// decay times.  With automatic, it does the work of off in a process with one core, and it reads the CPU limit for
// that when a helper runs and nothing read it before.  A process whose first thread ended keeps no helper, whatever
// the setting is.
template <class Ctx>
    requires CtxSetsMemoryHelper<Ctx>
void set_memory_helper(Ctx const& ctx, MemoryHelper setting) noexcept {
    detail::set_memory_helper_(
        setting, ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx));
}

[[nodiscard]] inline bool has_memory_helper() noexcept {
    return detail::memory_helper_cell.thread.run() == MemoryHelperRun::runs;
}

[[nodiscard]] inline MemoryHelperCounts memory_helper_counts() noexcept {
    return MemoryHelperCounts{.starts = detail::memory_helper_cell.starts.load_acquire(),
                              .refused_starts = detail::memory_helper_cell.refused_starts.load_acquire(),
                              .first_thread = detail::memory_helper_cell.first_thread.load_acquire(),
                              .cores = detail::memory_helper_cell.cores.load_acquire()};
}

// The decay time of each later helper, in place of kHostChunkDecay.
template <class Ctx>
    requires ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
void set_memory_helper_decay(Ctx const& /*ctx*/, ::foundation::os::Nanoseconds decay) noexcept {
    detail::memory_helper_cell.decay.store_release(decay.raw());
}

}  // namespace fixy::pages
