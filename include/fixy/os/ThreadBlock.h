#pragma once

// The thread-local block of a thread that sleeps for ever.
//
//   mint_thread_block(ctx)
//                    starts a thread that sleeps, and gives its block
//   ThreadBlock::of_calling_thread()
//                    the block of the thread that calls
//   block.pointer()  the thread pointer of the block
//
// Caller
//   A test that runs some threads of a program on one thread, such as the model
//   checker of test/model/.  A fiber of the test puts the thread pointer of a
//   block into its register, and it then has thread-locals of its own.  The mint
//   takes a context that owns Test.  Product code starts its threads through
//   fixy/os/ThreadTasks.h.
//
// Block
//   The C library makes the block when it starts a thread: the thread-locals of
//   each loaded object, the stack canary and the state of the C library.  No
//   public call makes a block alone.  So the door starts a thread, waits until
//   it runs, and lets it sleep.  The thread never uses its block again, so a
//   fiber can use it.
//
// Life
//   The thread sleeps in the kernel until the process ends, and nobody joins
//   it.  A signal with a handler can run on it for a moment.  A block is a
//   number, so a copy of it is permitted, and it is good until the process ends.
//
// The start is the raw start of fixy/os/RawThread.h, and the sleep is a wait on
// a futex word that nobody wakes.  The bodies are in
// src/fixy/os/ThreadBlock.cpp.

#include <fixy/os/Futex.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/RawThread.h>
#include <foundation/ByteSeal.h>
#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstdint>

namespace fixy::thread {

// The thread pointer of a thread: the address that its register for
// thread-locals holds.
enum class ThreadPointer : std::uint64_t {
};

namespace detail {

// Starts a thread that sleeps for ever, waits until it runs, and gives its
// thread pointer or the error of the start.
[[nodiscard]] ::foundation::core::Result<ThreadPointer, ::foundation::os::Errno>
start_sleeper(RawThreadKey key, ::fixy::futex::FutexKey futex) noexcept;

}  // namespace detail

// A context that can take a block: it owns Test, and its row admits the wait.
template <class Ctx>
concept CtxTakesThreadBlocks = ::foundation::effects::IsCtx<Ctx>
                            && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
                            && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::futex, Ctx>;

// The block of one thread (the block).
class ThreadBlock final {
public:
    [[nodiscard]] static ThreadBlock of_calling_thread() noexcept {
        return ThreadBlock{ThreadPointer{__builtin_bit_cast(std::uint64_t, __builtin_thread_pointer())}};
    }

    [[nodiscard]] constexpr ThreadPointer pointer() const noexcept { return pointer_; }

    friend constexpr bool operator==(ThreadBlock left, ThreadBlock right) noexcept {
        return left.pointer_ == right.pointer_;
    }

private:
    explicit constexpr ThreadBlock(ThreadPointer pointer) noexcept : pointer_{pointer} {}

    friend class ThreadBlockDoor;

    ThreadPointer pointer_{};
    // A copy of bytes builds no block (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

template <class Ctx>
    requires CtxTakesThreadBlocks<Ctx>
[[nodiscard]] ::foundation::core::Result<ThreadBlock, ::foundation::os::Errno>
mint_thread_block(Ctx const& ctx) noexcept;

// The one maker of the block of a sleeping thread, and the one door of a test to
// the key of the raw start (fixy/os/RawThread.h).  Its members are private, and
// its one friend is mint_thread_block.  The home row of utils/rule-table.txt
// names this header as its one home.  No object of the class exists.
class ThreadBlockDoor final : ::foundation::NoObject<ThreadBlockDoor> {
    [[nodiscard]] static constexpr RawThreadKey key_() noexcept { return RawThreadKey{}; }
    [[nodiscard]] static constexpr ThreadBlock make_(ThreadPointer pointer) noexcept { return ThreadBlock{pointer}; }

    template <class Ctx>
        requires CtxTakesThreadBlocks<Ctx>
    friend auto ::fixy::thread::mint_thread_block(Ctx const& ctx) noexcept
        -> ::foundation::core::Result<ThreadBlock, ::foundation::os::Errno>;
};

// Starts a thread that sleeps until the process ends, and gives its block or the
// error of the start.  Complexity: one start of a thread and one wait for it.
template <class Ctx>
    requires CtxTakesThreadBlocks<Ctx>
[[nodiscard]] ::foundation::core::Result<ThreadBlock, ::foundation::os::Errno>
mint_thread_block(Ctx const& ctx) noexcept {
    return detail::start_sleeper(ThreadBlockDoor::key_(),
                                 ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx))
        .map([](ThreadPointer pointer) noexcept { return ThreadBlockDoor::make_(pointer); });
}

}  // namespace fixy::thread
