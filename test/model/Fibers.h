#pragma once

// The fibers of the model checker, and the memory that each execution starts from.
//
//   Fibers        a stack and a block of thread-local storage for each thread of
//                 an execution, and the switch from one of them to the next
//   SavedMemory   the copy of the writable data of the program and of each block
//
// Block of a fiber
//   A fiber takes the block of a real thread that sleeps in the kernel for ever.
//   The C library made that block, with the thread-locals of each loaded object,
//   the stack canary and the state of the C library.  A switch puts the thread
//   pointer of the block into its register with the user instruction for it.  So a
//   switch costs about 26 ns on the host that measured it (AMD EPYC 9655), of
//   which the stack takes 11 ns.  A real thread for each fiber, with a futex for
//   the turn, costs 5,000 ns.
//
// Stack of a fiber
//   A stack has a guard below it (foundation/os/GuardedRegion.h).  A fiber that runs
//   over its stack ends the process by SIGSEGV, and it writes into no other stack.
//
// Copy of the data
//   save() keeps the writable segments of the program, without the part that the
//   loader made read-only, and the block of each fiber.  restore() puts the bytes
//   back.  The program is the first object that the loader names.  The runtime is a
//   shared library, so its own state is in no copy.  A stack goes not back: the build
//   fills each local variable that has no initializer.
//   A program with the libraries of the base has 16 MB of such data and writes some
//   pages of it.  A snapshot of a segment puts back the written pages only, with no
//   call of the kernel (fixy/os/RangeSnapshot.h).  The first write to a page is a
//   fault, and admit_write() opens the page for the rest of the process.  So the
//   snapshots stay between two searches, and save() keeps only the written pages
//   again.

#include "Host.h"
#include "Knowledge.h"
#include "ProgramMemory.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/RangeSnapshot.h>
#include <fixy/os/ThreadBlock.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/GuardedRegion.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test::model {

// Memory with a guard below it, which stays until the process ends.
[[nodiscard]] inline Address take_guarded_memory(std::size_t size) noexcept {
    ::foundation::os::GuardedRegion region =
        ::foundation::os::map_guarded_region(::fixy::ByteCount{size}).expect("the host gives memory for the checker");
    Address const first{static_cast<std::uint64_t>(region.address())};
    std::move(region).keep_until_exit();
    return first;
}

class Fibers final {
public:
    // Makes the stacks and the blocks.  A second call does nothing.
    void prepare() noexcept {
        if (caller_pointer_.raw() != 0) return;
        constexpr std::uint64_t kHasUserWrite = 2;  // HWCAP2_FSGSBASE
        std::uint64_t const features =
            ::foundation::os::read_auxiliary(::foundation::os::AuxiliaryEntry::hardware_caps2).value_or(0);
        if ((features & kHasUserWrite) == 0)
            ::fixy::fatal("the model checker needs a kernel that lets a program write its thread pointer");
        caller_pointer_ = pointer_of_(::fixy::thread::ThreadBlock::of_calling_thread());
        constexpr ::fixy::TestRunnerCtx kContext{::foundation::effects::testing::test()};
        for (ThreadIndex const thread : fibers_.indices()) {
            ::fixy::thread::ThreadBlock const block =
                ::fixy::thread::mint_thread_block(kContext).expect("the host gives a thread for a block");
            fibers_.set(thread, Fiber{.stack = take_guarded_memory(kStackBytes), .thread_pointer = pointer_of_(block)});
        }
    }

    // The fiber of thread starts at run_fiber, with an empty stack, at its next turn.
    void start(ThreadIndex thread) noexcept {
        // The six registers that the switch loads, the address where it goes on, and the
        // place of a return address, so run_fiber has the alignment of a called function.
        ::fixy::FixedArray<std::uint64_t, 8> const frame{0, 0, 0, 0, 0, 0, fiber_entry().raw(), 0};
        Address const top = address_after(fibers_.at(thread).stack, kStackBytes - 64 - sizeof(frame));
        copy_bytes(top, address_of_object(frame), sizeof(frame));
        saved_.set(thread, StackPointer{.top = top});
    }

    // Goes from the caller of the runtime to the fiber of thread, and comes back at the
    // end of the execution.
    void enter(ThreadIndex thread) noexcept {
        switch_stack(address_of_object(caller_), saved_.at(thread).top, fibers_.at(thread).thread_pointer);
    }
    // Goes from the fiber of from to the one of next, and comes back at the next turn of
    // from.
    void go(ThreadIndex from, ThreadIndex next) noexcept {
        switch_stack(address_of_object(saved_.at(from)), saved_.at(next).top, fibers_.at(next).thread_pointer);
    }
    // Goes back to the caller of the runtime.  The fiber that called it runs no
    // more before the next start.
    [[noreturn]] void leave() noexcept {
        StackPointer const unused{};
        switch_stack(address_of_object(unused), caller_.top, caller_pointer_);
        ::fixy::unreachable();
    }

    // The block of thread that stands where first stands for the caller.
    [[nodiscard]] Address block_of(ThreadIndex thread, Address first) const noexcept {
        std::uint64_t const distance = ::fixy::wrapping_sub(caller_pointer_.raw(), first.raw());
        return Address{::fixy::wrapping_sub(fibers_.at(thread).thread_pointer.raw(), distance)};
    }

private:
    static constexpr std::size_t kStackBytes = std::size_t{1} << 19U;

    [[nodiscard]] static Address pointer_of_(::fixy::thread::ThreadBlock block) noexcept {
        return Address{static_cast<std::uint64_t>(block.pointer())};
    }

    struct Fiber final {
        Address stack{std::uint64_t{0}};
        Address thread_pointer{std::uint64_t{0}};
    };

    // The stack pointer of a fiber that does not run.  The switch writes it.
    struct StackPointer final {
        Address top{std::uint64_t{0}};
    };

    ::fixy::FixedArray<Fiber, kThreads> fibers_{};
    ::fixy::FixedArray<StackPointer, kThreads> saved_{};
    StackPointer caller_{};
    Address caller_pointer_{std::uint64_t{0}};
};

class SavedMemory final {
public:
    // Copies the data of the program and its block of each fiber.  The handler of a fault
    // stands before the first call (admit_write).
    void save(Fibers const& fibers) noexcept {
        if (program_part_count() == 0) ::fixy::fatal("the loader names no program");
        bool const is_first = segments_.size() == 0;
        for (std::size_t place = 0; place < program_part_count(); ++place) {
            ProgramPart const part = program_part(place);
            if (part.kind == PartKind::writable && is_first) prepare_segment_(part);
            if (part.kind == PartKind::thread_block && own_thread_block().raw() != 0) save_blocks_(fibers, part.size);
        }
        // The handler finds each snapshot in the list from the first keep() on.
        for (::fixy::snapshot::RangeSnapshot const& segment : segments_)
            segment.keep();
    }

    // Puts each byte back.  Complexity: linear in the pages that the program wrote,
    // and in the bytes of the blocks.
    void restore() const noexcept {
        for (::fixy::snapshot::RangeSnapshot const& segment : segments_)
            segment.rewind();
        for (Block const& block : blocks_)
            copy_bytes(block.first, block.copy, block.size);
    }

    // Opens the page of the first write of the program to it.  False for an address with a
    // different fault.
    [[nodiscard]] bool admit_write(Address address) const noexcept {
        for (::fixy::snapshot::RangeSnapshot const& segment : segments_)
            if (segment.admit_write(::fixy::snapshot::RangeAddress{address.raw()})) return true;
        return false;
    }

private:
    struct Block final {
        Address first{std::uint64_t{0}};
        Address copy{std::uint64_t{0}};
        std::size_t size = 0;
    };

    // The blocks and their sizes are the same for each search of the process.
    void save_blocks_(Fibers const& fibers, std::size_t size) noexcept {
        if (blocks_.size() == 0) {
            for (ThreadIndex const thread : ::fixy::IndexRange<kThreads>{}) {
                keep(blocks_, Block{.first = fibers.block_of(thread, own_thread_block()),
                                    .copy = take_guarded_memory(size),
                                    .size = size});
            }
        }
        for (Block const& block : blocks_)
            copy_bytes(block.copy, block.first, block.size);
    }

    // A writable segment without its first part that the loader made read-only.
    void prepare_segment_(ProgramPart const& segment) noexcept {
        std::uint64_t first = segment.first.raw() & ~(kPageBytes - 1);
        std::uint64_t const end = (segment.first.raw() + segment.size + kPageBytes - 1) & ~(kPageBytes - 1);
        for (std::size_t place = 0; place < program_part_count(); ++place) {
            ProgramPart const part = program_part(place);
            if (part.kind != PartKind::locked) continue;
            std::uint64_t const locked_end = (part.first.raw() + part.size) & ~(kPageBytes - 1);
            if (part.first.raw() < end && locked_end > first) first = locked_end;
        }
        if (first >= end) return;
        constexpr ::fixy::TestRunnerCtx kContext{::foundation::effects::testing::test()};
        // The loader gives each segment one time, and the list takes them one time.
        ::fixy::snapshot::RangeRight right = ::fixy::snapshot::mint_process_range_right(
            kContext, ::fixy::snapshot::PageRange{.first = ::fixy::snapshot::RangeAddress{first},
                                                  .size = ::fixy::ByteCount{end - first}});
        ::fixy::snapshot::RangeSnapshot taken =
            ::fixy::snapshot::mint_range_snapshot(kContext, std::move(right))
                .match([](::fixy::snapshot::RangeSnapshot snapshot) noexcept { return snapshot; },
                       [](::fixy::snapshot::RefusedSnapshot) noexcept -> ::fixy::snapshot::RangeSnapshot {
                           ::fixy::fatal("the kernel keeps no copy of the data of the program");
                       });
        static_cast<void>(
            segments_.append(std::move(taken)).ok().expect("the program has at most eight writable segments"));
    }

    ::fixy::FixedList<::fixy::snapshot::RangeSnapshot, 8> segments_{};
    ::fixy::FixedList<Block, kThreads> blocks_{};
};

}  // namespace crucible::test::model
