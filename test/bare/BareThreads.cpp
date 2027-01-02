// The raw door of a thread (fixy/os/RawThread.h) for a program with no C library (test/bare/BareLibrary.h).
//
// The unit defines each function of that door.  The link of a bare program then takes them from here, and it takes
// no member of fixy that includes <pthread.h>.  The thread door of fixy/os/ThreadTasks.h runs on them unchanged.
//
// Block of a thread
//   Each thread has one block of memory.  From its low end upward:
//     guard                 no access, for a handler that overflows the signal stack
//     signal stack          the alternate signal stack of the thread
//     second guard          no access, for a body that overflows its stack.  It has one page more than the guard, so
//                           the stack pointer of such a fault lies outside of the signal stack, and the kernel then
//                           calls the handler there
//     stack                 the stack_bytes of the options
//     thread storage        the cells of the program, and the record of the thread
//
// Start
//   The starter fills the thread storage and starts the thread with clone, which sets its thread pointer.  So the
//   thread is complete at its first instruction.  It then takes its signal stack itself, beside the next starts of
//   the call.
//
// CPUs and policy
//   The kernel refuses a mask with no CPU that the process can use, and the starter then gets the error.  A call
//   starts with the CPUs of its starter as the ones that the kernel accepts.  A thread whose mask has one of them
//   takes the mask itself.  For another mask, and for each change of the policy, the starter asks the kernel after
//   the start, and the thread waits for its word.  Mostly the thread does not run before that word, because it
//   begins in the queue of the CPU of the starter.  After a refusal the thread ends and runs nothing.
//   For its first kPlacedThreads such threads the starter asks for the CPUs of the thread.  For the next one it asks
//   for all CPUs of the call, and it reads back which of them the kernel gave.  Then the other threads take their
//   masks themselves.  That one thread moves two times, so the question pays only in a call with more threads.  A
//   kernel with more CPUs than a mask can hold refuses the read.  The starter then asks for each thread alone.
//   When the process loses a CPU after such a read, the thread keeps the CPUs that the kernel gave it, as a thread
//   does that started before the loss.
//
// End
//   The thread gives the pages below the top of its stack back, and it ends with the exit of one thread.  The kernel
//   then clears the id in the record and wakes the joiner, after the last use of the block by the thread.
//
// Kept blocks
//   The blocks of the last kKeptBlocks ended threads stay for later starts, with at most 16 KiB of pages for each
//   and kMostKeptBytes of addresses for all.  end_joins() and a refused start unmap the others.  The blocks of one
//   call mostly stand side by side, and one system call unmaps such a run.  A run whose unmap the kernel refuses
//   waits for the next time.  When the kernel refuses the map of a block, the start unmaps the kept ones and asks a
//   second time.
//   One lock covers the lists of the blocks.  It blocks: a waiter sleeps in the kernel after a short spin.  A spin with
//   no end is not correct there.  A waiter with a real-time policy can stand on the one CPU of the holder, and the
//   holder then never runs again to give the lock back.
//
// Guards
//   A guard is a mark in the page table (MADV_GUARD_INSTALL), which splits no mapping.  A kernel before Linux 6.13
//   refuses the mark, and qemu user mode takes the advice and does nothing.  So the first start asks the kernel to
//   write into the first guard.  When the mark is refused or the write succeeds, each guard is a mapping with no
//   access.

#include "BareLibrary.h"

#include <fixy/Ctx.h>
#include <fixy/os/RawThread.h>
#include <fixy/os/SpinLock.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/Errno.h>
#include <foundation/os/SignalWords.h>

#include <cstddef>
#include <cstdint>
#include <utility>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[raw-thread-blocks]: a thread starts with the calls of the kernel alone, and its record, its stack and its thread storage stand at raw addresses of its block of memory")

#include <asm/unistd.h>
#include <linux/futex.h>
#include <linux/mman.h>
#include <linux/sched.h>

namespace crucible::test::bare {

namespace {

using ::fixy::thread::ThreadOptions;
using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::os::Errno;

// One system call, with the raw answer of the kernel.
[[gnu::always_inline]] inline long issue(long number, std::uint64_t first, std::uint64_t second = 0,
                                         std::uint64_t third = 0, std::uint64_t fourth = 0, std::uint64_t fifth = 0,
                                         std::uint64_t sixth = 0) noexcept {
#if defined(__x86_64__)
    long answer = number;
    register std::uint64_t in_fourth asm("r10") = fourth;
    register std::uint64_t in_fifth asm("r8") = fifth;
    register std::uint64_t in_sixth asm("r9") = sixth;
    asm volatile("syscall"
                 : "+a"(answer)
                 : "D"(first), "S"(second), "d"(third), "r"(in_fourth), "r"(in_fifth), "r"(in_sixth)
                 : "rcx", "r11", "memory");
    return answer;
#elif defined(__aarch64__)
    register long call asm("x8") = number;
    register std::uint64_t answer asm("x0") = first;
    register std::uint64_t in_second asm("x1") = second;
    register std::uint64_t in_third asm("x2") = third;
    register std::uint64_t in_fourth asm("x3") = fourth;
    register std::uint64_t in_fifth asm("x4") = fifth;
    register std::uint64_t in_sixth asm("x5") = sixth;
    asm volatile("svc 0"
                 : "+r"(answer)
                 : "r"(call), "r"(in_second), "r"(in_third), "r"(in_fourth), "r"(in_fifth), "r"(in_sixth)
                 : "memory", "cc");
    return ::foundation::core::wrapping_narrow<long>(answer);
#endif
}

template <class T>
[[nodiscard]] std::uint64_t address_of(T const& object) noexcept {
    return __builtin_bit_cast(std::uint64_t, __builtin_addressof(object));
}

// On x86-64 the thread pointer names itself, the canary stands at 0x28 and the pointer guard at 0x30.  On aarch64
// the compiler reads no word there.
struct RecordAtPointer final {
    std::uint64_t self = 0;
    std::uint64_t unused[4]{};
    std::uint64_t canary = 0;
    std::uint64_t pointer_guard = 0;
    std::uint64_t rest = 0;
};

constexpr std::uint32_t kKeptBlocks = 4;
// The limit of the cache of stacks of glibc.
constexpr std::uint64_t kMostKeptBytes = std::uint64_t{40} << 20;
constexpr std::uint32_t kPlacedThreads = 2;
// A multiple of each page size of the two architectures, apart from the one of 64 KiB.
constexpr std::uint64_t kLeastWarmBytes = 16384;
constexpr std::uint64_t kLeastStackBytes = 16384;
constexpr std::uint64_t kLeastSignalStackBytes = std::uint64_t{256} * 1024;

// The word of the starter to a new thread.
constexpr std::uint32_t kGo = 0;
constexpr std::uint32_t kHeld = 1;
constexpr std::uint32_t kAwaited = 2;
constexpr std::uint32_t kRefused = 3;

// The record of a thread.  On x86-64 the thread pointer names it, and its first words are the ones of the thread
// pointer.  On aarch64 it stands below the two free words of the thread pointer.
struct ThreadRecord final {
    RecordAtPointer at_pointer{};
    // The id of the thread.  The kernel writes it in the start and clears it at the end.
    std::uint32_t id = 0;
    std::uint32_t word = kGo;
    void* (*routine)(void*) = nullptr;
    void* argument = nullptr;
    std::uint64_t first = 0;
    std::uint64_t bytes = 0;
    std::uint64_t guard_bytes = 0;
    // The CPUs that the thread takes itself.
    AffinityMask own_cpus{};
};

// A block of memory with no thread.
struct Block final {
    std::uint64_t first = 0;
    std::uint64_t bytes = 0;
    std::uint64_t guard_bytes = 0;
    // The address of the next block of the chain, or zero.
    std::uint64_t next = 0;
};

// The kept blocks in the order of the ends of their threads, and the chain of the blocks that go back.  A block of the
// chain holds its own row at its high end, and the chain begins with the address of a row.
struct BlockLists final {
    Block kept[kKeptBlocks]{};
    std::uint32_t count_of_kept = 0;
    std::uint64_t chain = 0;
};
struct BlockListsTag final {};
constinit ::fixy::spin::BlockingLocked<BlockLists, BlockListsTag, ::fixy::GateLevel{1}> block_lists{};
// The context of the lock: its waiter sleeps in the kernel.
namespace eff = ::foundation::effects;
using ListsCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
[[nodiscard]] constexpr ListsCtx grant_lists() noexcept { return ListsCtx{eff::testing::bg()}; }

constinit std::uint32_t has_started = 0;
// What the process knows of the mark of a guard.
constexpr std::uint32_t kMarkUnknown = 0;
constexpr std::uint32_t kMarkHolds = 1;
constexpr std::uint32_t kMarkAbsent = 2;
constinit std::uint32_t guard_mark = kMarkUnknown;

[[nodiscard]] std::uint64_t round_up(std::uint64_t value, std::uint64_t unit) noexcept {
    return (value + unit - 1) / unit * unit;
}

[[nodiscard]] std::uint64_t page_bytes() noexcept {
    return ::foundation::os::read_auxiliary(::foundation::os::AuxiliaryEntry::page_size).value_or(4096);
}

// The bytes at the top of a block whose pages can stay.
[[nodiscard]] std::uint64_t warm_bytes() noexcept { return round_up(kLeastWarmBytes, page_bytes()); }

// The size of SIGSTKSZ of a C library, with a floor far above the use of a handler.
[[nodiscard]] std::uint64_t signal_stack_bytes() noexcept {
    std::uint64_t const least =
        ::foundation::os::read_auxiliary(::foundation::os::AuxiliaryEntry::minimum_signal_stack).value_or(0) * 4;
    return round_up(least > kLeastSignalStackBytes ? least : kLeastSignalStackBytes, page_bytes());
}

// The places of the parts of a block, from its high end downward.
struct BlockPlaces final {
    std::uint64_t record = 0;
    std::uint64_t pointer = 0;
    std::uint64_t storage = 0;
    std::uint64_t stack_end = 0;
};
[[nodiscard]] BlockPlaces places_of(std::uint64_t end, ThreadStorage const& storage) noexcept {
    BlockPlaces places{};
#if defined(__x86_64__)
    places.record = (end - sizeof(ThreadRecord)) / 64 * 64;
    places.pointer = places.record;
    places.storage = places.record - round_up(storage.bytes, storage.alignment);
    places.stack_end = places.storage / 64 * 64;
#elif defined(__aarch64__)
    places.storage = (end - storage.bytes) / 64 * 64;
    places.pointer = places.storage - round_up(16, storage.alignment);
    places.record = (places.pointer - sizeof(ThreadRecord)) / 64 * 64;
    places.stack_end = places.record;
#endif
    return places;
}

// The bytes that the storage and the record take at the most, with their alignments.
[[nodiscard]] std::uint64_t tail_bytes(ThreadStorage const& storage) noexcept {
    return sizeof(ThreadRecord) + storage.bytes + 4 * 64;
}

[[nodiscard]] bool is_refusal(long answer) noexcept { return answer < 0 && answer > -4096; }

// Takes a kept block of these sizes, the last one first, and gives its first address.  Gives zero for none.
[[nodiscard]] std::uint64_t take_kept_block(std::uint64_t bytes, std::uint64_t guard_bytes) noexcept {
    return block_lists.with(grant_lists(), [bytes, guard_bytes](BlockLists& lists) noexcept -> std::uint64_t {
        for (std::uint32_t place = lists.count_of_kept; place > 0; --place) {
            Block const block = lists.kept[place - 1];
            if (block.bytes != bytes || block.guard_bytes != guard_bytes) continue;
            for (std::uint32_t next = place; next < lists.count_of_kept; ++next)
                lists.kept[next - 1] = lists.kept[next];
            --lists.count_of_kept;
            return block.first;
        }
        return 0;
    });
}

// Takes the access to the guard of a block.  Gives true when the kernel did it.
[[nodiscard]] bool guard_block(std::uint64_t first, std::uint64_t guard_bytes) noexcept {
    std::uint32_t const known = __atomic_load_n(&guard_mark, __ATOMIC_RELAXED);
    if (known != kMarkAbsent && issue(__NR_madvise, first, guard_bytes, MADV_GUARD_INSTALL) == 0) {
        if (known == kMarkHolds) return true;
        // The kernel writes the CPUs of the thread to the address, which fails at a guard.
        bool const holds =
            issue(__NR_sched_getaffinity, 0, sizeof(AffinityMask), first) == -static_cast<long>(Errno::efault);
        __atomic_store_n(&guard_mark, holds ? kMarkHolds : kMarkAbsent, __ATOMIC_RELAXED);
        if (holds) return true;
    }
    return issue(__NR_mprotect, first, guard_bytes, PROT_NONE) == 0;
}

// Maps the memory of a block, with its two guards.  Gives zero for a refusal.
[[nodiscard]] std::uint64_t map_block(std::uint64_t bytes, std::uint64_t guard_bytes) noexcept {
    long const first = issue(__NR_mmap, 0, bytes, PROT_READ | PROT_WRITE,
                             MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK | MAP_NORESERVE, ~std::uint64_t{0}, 0);
    if (is_refusal(first)) return 0;
    std::uint64_t const place = ::foundation::core::wrapping_narrow<std::uint64_t>(first);
    if (guard_block(place, guard_bytes)
        && guard_block(place + guard_bytes + signal_stack_bytes(), guard_bytes + page_bytes()))
        return place;
    static_cast<void>(issue(__NR_munmap, place, bytes));
    return 0;
}

// Puts a block at the begin of the chain.
void chain_block(BlockLists& lists, Block block) noexcept {
    block.next = lists.chain;
    lists.chain = block.first + block.bytes - sizeof(Block);
    *__builtin_bit_cast(Block*, lists.chain) = block;
}

// Moves the oldest kept block to the chain.
void chain_oldest(BlockLists& lists) noexcept {
    chain_block(lists, lists.kept[0]);
    for (std::uint32_t place = 1; place < lists.count_of_kept; ++place)
        lists.kept[place - 1] = lists.kept[place];
    --lists.count_of_kept;
}

// Keeps the block of an ended thread.  The oldest kept blocks make room for it, and go to the chain.  A block that is
// larger than the limit goes there itself.
void give_block(ThreadRecord const& record) noexcept {
    Block const block{.first = record.first, .bytes = record.bytes, .guard_bytes = record.guard_bytes};
    block_lists.with(grant_lists(), [block](BlockLists& lists) noexcept {
        if (block.bytes > kMostKeptBytes) return chain_block(lists, block);
        std::uint64_t bytes = block.bytes;
        for (std::uint32_t place = 0; place < lists.count_of_kept; ++place)
            bytes += lists.kept[place].bytes;
        while (lists.count_of_kept == kKeptBlocks || bytes > kMostKeptBytes) {
            bytes -= lists.kept[0].bytes;
            chain_oldest(lists);
        }
        lists.kept[lists.count_of_kept] = block;
        ++lists.count_of_kept;
    });
}

// Moves each kept block to the chain.
void chain_kept_blocks() noexcept {
    block_lists.with(grant_lists(), [](BlockLists& lists) noexcept {
        while (lists.count_of_kept > 0)
            chain_oldest(lists);
    });
}

// Takes the whole chain of the blocks that go back, and gives the address of its first row, or zero.
[[nodiscard]] std::uint64_t take_chain() noexcept {
    return block_lists.with(grant_lists(), [](BlockLists& lists) noexcept {
        std::uint64_t const chain = lists.chain;
        lists.chain = 0;
        return chain;
    });
}

// Unmaps a run of blocks.  A run that the kernel refuses goes back to the chain as one block.
void unmap_run(std::uint64_t first, std::uint64_t end) noexcept {
    if (first == end || issue(__NR_munmap, first, end - first) == 0) return;
    Block const run{.first = first, .bytes = end - first};
    block_lists.with(grant_lists(), [run](BlockLists& lists) noexcept { chain_block(lists, run); });
}

// Unmaps the blocks of the chain, with one call for each run of blocks that stand side by side.  The row of a block
// is read before the call that unmaps it.
void unmap_ended_blocks() noexcept {
    std::uint64_t first = 0;
    std::uint64_t end = 0;
    for (std::uint64_t place = take_chain(); place != 0;) {
        Block const row = *__builtin_bit_cast(Block const*, place);
        std::uint64_t const block_end = row.first + row.bytes;
        place = row.next;
        if (row.first == end) {
            end = block_end;
        } else if (block_end == first) {
            first = row.first;
        } else {
            unmap_run(first, end);
            first = row.first;
            end = block_end;
        }
    }
    unmap_run(first, end);
}

// Waits for the word of the starter.  The thread sleeps at once, because the starter can need this CPU.
[[nodiscard]] std::uint32_t await_word(ThreadRecord& record) noexcept {
    std::uint32_t word = kHeld;
    if (__atomic_load_n(&record.word, __ATOMIC_ACQUIRE) == kHeld
        && __atomic_compare_exchange_n(&record.word, &word, kAwaited, false, __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE))
        while (__atomic_load_n(&record.word, __ATOMIC_ACQUIRE) == kAwaited)
            static_cast<void>(issue(__NR_futex, address_of(record.word), FUTEX_WAIT_PRIVATE, kAwaited, 0));
    return __atomic_load_n(&record.word, __ATOMIC_ACQUIRE);
}

// Waits until the kernel cleared the id of a thread.  The kernel wakes the word with the key of a shared futex, so
// the wait is a shared one too.
void await_end(ThreadRecord const& record) noexcept {
    for (;;) {
        std::uint32_t const id = __atomic_load_n(&record.id, __ATOMIC_ACQUIRE);
        if (id == 0) return;
        static_cast<void>(issue(__NR_futex, address_of(record.id), FUTEX_WAIT, id, 0));
    }
}

// Ends the calling thread alone.
[[noreturn]] void end_thread() noexcept {
    for (;;)
        static_cast<void>(issue(__NR_exit, 0));
}

// The function of a thread on its own stack.
[[noreturn]] void live(ThreadRecord& record) noexcept {
    if (await_word(record) == kRefused) end_thread();
    if (!record.own_cpus.is_empty())
        static_cast<void>(issue(__NR_sched_setaffinity, 0, sizeof(record.own_cpus), address_of(record.own_cpus)));
    ::foundation::os::KernelSignalStack const signal_stack{
        .first = record.first + record.guard_bytes, .flags = 0, .bytes = signal_stack_bytes()};
    if (issue(__NR_sigaltstack, address_of(signal_stack), 0) != 0)
        ::foundation::core::fatal("bare: the kernel refused the signal stack of a new thread");

    static_cast<void>(record.routine(record.argument));

    end_thread_of_library();
    // The frames here stand at the top of the stack, so the pages below its warm bytes hold nothing.
    std::uint64_t const first = record.first + record.guard_bytes;
    std::uint64_t const last = record.first + record.bytes - warm_bytes();
    static_cast<void>(issue(__NR_madvise, first, last - first, MADV_DONTNEED));
    end_thread();
}

}  // namespace

}  // namespace crucible::test::bare

// The start of a thread: the system call clone, and in the new thread crucible_live_bare(record).  The two
// architectures take the last two arguments of the call in different orders.
extern "C" long crucible_clone_bare(std::uint64_t flags, std::uint64_t stack_end, std::uint64_t parent_id,
                                    std::uint64_t child_id, std::uint64_t pointer, void* record) noexcept;
extern "C" [[noreturn]] void crucible_live_bare(::crucible::test::bare::ThreadRecord* record) noexcept;
void crucible_live_bare(::crucible::test::bare::ThreadRecord* record) noexcept {
    ::crucible::test::bare::live(*record);
}
#if defined(__x86_64__)
asm(".pushsection .text\n"
    ".type crucible_clone_bare, @function\n"
    "crucible_clone_bare:\n"
    "  endbr64\n"
    "  movq %rcx, %r10\n"
    "  movl $56, %eax\n"
    "  syscall\n"
    "  testq %rax, %rax\n"
    "  jz 1f\n"
    "  ret\n"
    "1:\n"
    "  xorl %ebp, %ebp\n"
    "  movq %r9, %rdi\n"
    "  call crucible_live_bare\n"
    "  ud2\n"
    ".size crucible_clone_bare, . - crucible_clone_bare\n"
    ".popsection\n");
#elif defined(__aarch64__)
asm(".pushsection .text\n"
    ".type crucible_clone_bare, %function\n"
    "crucible_clone_bare:\n"
    "  hint 34\n"
    "  mov x6, x3\n"
    "  mov x3, x4\n"
    "  mov x4, x6\n"
    "  mov x8, 220\n"
    "  svc 0\n"
    "  cbz x0, 1f\n"
    "  ret\n"
    "1:\n"
    "  mov x29, xzr\n"
    "  mov x30, xzr\n"
    "  mov x0, x5\n"
    "  bl crucible_live_bare\n"
    "  brk 1\n"
    ".size crucible_clone_bare, . - crucible_clone_bare\n"
    ".popsection\n");
#endif

namespace crucible::test::bare {

namespace {

// The attributes of the threads of one call, and what the starter learned from the kernel in the call.
class CallAttributes {
public:
    using Cpus = ::foundation::algebra::lattices::AffinityMask;

    CallAttributes(ThreadOptions const& options, ::fixy::thread::StartPolicy policy) noexcept
        : stack_bytes{options.stack_bytes},
          guard_bytes{options.guard_bytes},
          cpus{options.affinity},
          is_ordinary{policy == ::fixy::thread::StartPolicy::ordinary},
          cpus_of_call_{options.affinity},
          accepted_{options.affinity.is_empty() ? Cpus{} : read_cpus(0).value_or(Cpus{})} {}

    // True when the starter asks the kernel for the thread.
    [[nodiscard]] bool holds_thread() const noexcept {
        return is_ordinary || (!cpus.is_empty() && !has_common_cpu(cpus, accepted_));
    }

    // Asks the kernel for the CPUs and the policy of a held thread, and then gives the thread its word.  Gives 0,
    // or the number of the error of the kernel.
    [[nodiscard]] int place(ThreadRecord& record, std::uint64_t id) const noexcept {
        long answer = cpus.is_empty() ? 0 : ask_for_cpus(record, id);
        if (!is_refusal(answer) && is_ordinary) {
            // The record of the priority holds one int, which is zero for the ordinary policy.
            std::int32_t const priority = 0;
            answer = issue(__NR_sched_setscheduler, id, SCHED_NORMAL, address_of(priority));
        }
        bool const is_refused = is_refusal(answer);
        if (__atomic_exchange_n(&record.word, is_refused ? kRefused : kGo, __ATOMIC_ACQ_REL) == kAwaited)
            static_cast<void>(issue(__NR_futex, address_of(record.word), FUTEX_WAKE_PRIVATE, 1));
        return is_refused ? ::foundation::core::wrapping_narrow<int>(-answer) : 0;
    }

    std::uint64_t stack_bytes = 0;
    std::uint64_t guard_bytes = 0;
    // The CPUs of the next thread.
    Cpus cpus{};
    bool is_ordinary = false;

private:
    [[nodiscard]] static bool has_common_cpu(Cpus const& left, Cpus const& right) noexcept {
        return !::foundation::algebra::lattices::AffinityLattice::meet(left, right).is_empty();
    }
    // The CPUs of a thread of the process, or of the calling one for the id zero.  Gives no value when the kernel
    // refuses the read.
    [[nodiscard]] static ::foundation::core::Option<Cpus> read_cpus(std::uint64_t id) noexcept {
        Cpus read{};
        if (is_refusal(issue(__NR_sched_getaffinity, id, sizeof(read), address_of(read))))
            return ::foundation::core::none;
        return ::foundation::core::some(read);
    }
    [[nodiscard]] static long set_cpus(std::uint64_t id, Cpus const& cpus_of_thread) noexcept {
        return issue(__NR_sched_setaffinity, id, sizeof(cpus_of_thread), address_of(cpus_of_thread));
    }
    [[nodiscard]] long ask_for_cpus(ThreadRecord& record, std::uint64_t id) const noexcept {
        bool const asks_for_all = count_of_placed_ == kPlacedThreads && !is_read_refused_;
        Cpus const& asked = asks_for_all ? cpus_of_call_ : cpus;
        if (count_of_placed_ < kPlacedThreads) ++count_of_placed_;
        long const answer = set_cpus(id, asked);
        if (is_refusal(answer) || asked != cpus_of_call_) return answer;
        ::foundation::core::Option<Cpus> given = read_cpus(id);
        if (given.is_none()) {
            is_read_refused_ = true;
            return asked == cpus ? answer : set_cpus(id, cpus);
        }
        accepted_ =
            ::foundation::algebra::lattices::AffinityLattice::join(accepted_, std::move(given).value_or(Cpus{}));
        if (!has_common_cpu(cpus, accepted_)) return -static_cast<long>(Errno::einval);
        if (asked != cpus) record.own_cpus = cpus;
        return 0;
    }

    Cpus cpus_of_call_{};
    mutable Cpus accepted_{};
    mutable std::uint32_t count_of_placed_ = 0;
    mutable bool is_read_refused_ = false;
};

// Gives the next thread of a call its one CPU, when the options want that.  Complexity: O(CPUs of the options).
void choose_cpu(CallAttributes& attributes, ThreadOptions const& options, std::uint64_t position) noexcept {
    if (options.placement != ::fixy::thread::ThreadPlacement::OneCpuEach || options.affinity.is_empty()) return;
    std::uint64_t count = 0;
    for ([[maybe_unused]] auto const cpu : options.affinity)
        ++count;
    std::uint64_t left = position % count;
    for (auto const cpu : options.affinity) {
        if (left == 0) {
            attributes.cpus = ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a mask has a mask");
            return;
        }
        --left;
    }
}

// Starts a thread on a block of its own, and gives 0 or the number of the error.  The handle is the address of the
// record of the thread.
[[nodiscard]] int start_on_block(CallAttributes const& attributes, std::uint64_t& handle, void* (*routine)(void*),
                                 void* argument) noexcept {
    ThreadStorage const storage = storage_of_program();
    std::uint64_t const page = page_bytes();
    // The sizes of the options can have each value, and a block that fits into no address space gets no memory.
    std::uint64_t const own_bytes = page + signal_stack_bytes() + tail_bytes(storage);
    std::uint64_t guard = 0;
    std::uint64_t bytes = 0;
    if (__builtin_add_overflow(attributes.guard_bytes, page - 1, &guard)
        || __builtin_add_overflow(attributes.stack_bytes, own_bytes + page - 1, &bytes)
        || __builtin_add_overflow(bytes, guard, &bytes) || __builtin_add_overflow(bytes, guard, &bytes))
        return static_cast<int>(Errno::eagain);
    guard = guard / page * page;
    bytes = bytes / page * page;

    std::uint64_t first = take_kept_block(bytes, guard);
    bool const is_used = first != 0;
    if (!is_used) first = map_block(bytes, guard);
    if (first == 0) {
        chain_kept_blocks();
        unmap_ended_blocks();
        first = map_block(bytes, guard);
    }
    if (first == 0) return static_cast<int>(Errno::eagain);

    BlockPlaces const places = places_of(first + bytes, storage);
    auto const* const image = __builtin_bit_cast(std::uint8_t const*, storage.image);
    auto* const cells = __builtin_bit_cast(std::uint8_t*, places.storage);
    for (std::uint64_t byte = 0; byte < storage.file_bytes; ++byte)
        cells[byte] = image[byte];
    // The kernel gives zeros for a block with no earlier thread.
    for (std::uint64_t byte = storage.file_bytes; is_used && byte < storage.bytes; ++byte)
        cells[byte] = 0;
    RandomWords const words = read_guard_words();
    bool const is_held = attributes.holds_thread();
    ThreadRecord& record = *__builtin_bit_cast(ThreadRecord*, places.record);
    record = ThreadRecord{
        .at_pointer = {.self = places.pointer, .canary = words.canary, .pointer_guard = words.pointer_guard},
        .id = 1,
        .word = is_held ? kHeld : kGo,
        .routine = routine,
        .argument = argument,
        .first = first,
        .bytes = bytes,
        .guard_bytes = guard,
        .own_cpus = is_held ? AffinityMask{} : attributes.cpus};

    constexpr std::uint64_t flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM
                                  | CLONE_SETTLS | CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
    std::uint64_t const id_word = address_of(record.id);
    long const id = crucible_clone_bare(flags, places.stack_end, id_word, id_word, places.pointer, &record);
    if (is_refusal(id)) {
        give_block(record);
        unmap_ended_blocks();
        return ::foundation::core::wrapping_narrow<int>(-id);
    }
    __atomic_store_n(&has_started, 1U, __ATOMIC_RELEASE);
    if (is_held) {
        int const code = attributes.place(record, ::foundation::core::wrapping_narrow<std::uint64_t>(id));
        if (code != 0) {
            await_end(record);
            give_block(record);
            unmap_ended_blocks();
            return code;
        }
    }
    handle = places.record;
    return 0;
}

[[nodiscard]] bool knows_a_start() noexcept { return __atomic_load_n(&has_started, __ATOMIC_ACQUIRE) != 0; }

// The error of options with a stack that is too small, and the test of the options.
constexpr int kWrongOptions = static_cast<int>(Errno::einval);
[[nodiscard]] bool can_hold_stack(ThreadOptions const& options) noexcept {
    return options.stack_bytes >= kLeastStackBytes;
}

[[nodiscard]] int try_join(std::uint64_t handle) noexcept {
    ThreadRecord const& record = *__builtin_bit_cast(ThreadRecord const*, handle);
    if (__atomic_load_n(&record.id, __ATOMIC_ACQUIRE) != 0) return static_cast<int>(Errno::ebusy);
    give_block(record);
    return 0;
}

[[nodiscard]] int join(std::uint64_t handle) noexcept {
    ThreadRecord const& record = *__builtin_bit_cast(ThreadRecord const*, handle);
    await_end(record);
    give_block(record);
    return 0;
}

}  // namespace

}  // namespace crucible::test::bare

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[raw-thread-door](declaration): a second implementation of the raw door of a thread for a program with no C library, which the link takes in place of the one of the base")

namespace fixy::thread::detail {

class StartAttributes final : public ::crucible::test::bare::CallAttributes {
public:
    using CallAttributes::CallAttributes;
};

int with_start_attributes(RawThreadKey, ThreadOptions const& options, StartPolicy policy,
                          AttributesCall const& call) noexcept {
    if (!::crucible::test::bare::can_hold_stack(options)) return ::crucible::test::bare::kWrongOptions;
    StartAttributes attributes{options, policy};
    return call(attributes);
}

int place_task(StartAttributes& attributes, ThreadOptions const& options, TaskPosition position) noexcept {
    ::crucible::test::bare::choose_cpu(attributes, options, position.raw());
    return 0;
}

bool has_started_thread() noexcept { return ::crucible::test::bare::knows_a_start(); }

int start_thread(StartAttributes const& attributes, std::uint64_t& handle, void* (*routine)(void*),
                 void* argument) noexcept {
    return ::crucible::test::bare::start_on_block(attributes, handle, routine, argument);
}

int try_join_thread(RawThreadKey, std::uint64_t handle) noexcept { return ::crucible::test::bare::try_join(handle); }

int join_thread(RawThreadKey, std::uint64_t handle) noexcept { return ::crucible::test::bare::join(handle); }

void end_joins() noexcept { ::crucible::test::bare::unmap_ended_blocks(); }

bool gives_signal_stack() noexcept { return true; }

// No cancel exists here.
void turn_cancellation_off() noexcept {}

}  // namespace fixy::thread::detail

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
