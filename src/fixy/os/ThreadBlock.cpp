// The door of fixy/os/ThreadBlock.h: a thread of the C library that tells its
// thread pointer and then sleeps for ever.  The raw start comes from
// fixy/os/RawThread.h, and the two waits come from fixy/os/Futex.h, so this file
// includes no header of the kernel and no header of the C library.

#include <fixy/os/ThreadBlock.h>

#include <fixy/os/Futex.h>
#include <foundation/core/Fatal.h>
#include <foundation/os/Errno.h>

#include <cstdint>

namespace fixy::thread::detail {

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

enum class SleeperState : std::uint32_t {
    starting,
    asleep,
};

// What the thread tells its starter.  It lives in the frame of the starter,
// which goes on as soon as the state is asleep.
struct Sleeper final {
    ::fixy::futex::FutexKey futex;
    ThreadPointer pointer{};
    ::fixy::futex::StateWord<SleeperState> state{SleeperState::starting};
};

// Waits while the word holds state.  A signal and a changed word end one wait,
// and the caller then reads the word again.
void wait_while(::fixy::futex::FutexKey key, ::fixy::futex::StateWord<SleeperState> const& word,
                SleeperState state) noexcept {
    ::fixy::futex::detail::wait_on(key, word, state, core::none)
        .match([](::fixy::futex::WaitEnd) noexcept {},
               [](os::Errno error) noexcept {
                   core::fatal("a thread of the block door cannot sleep: the futex wait failed with the error {}",
                               static_cast<int>(error));
               });
}

// The function of the thread.  The starter can end its frame after the
// exchange, so the thread takes each part of it before, and the wake takes only
// the address (the wake at an address of fixy/os/Futex.h).
void* run_sleeper(void* argument) noexcept {
    Sleeper& sleeper = *static_cast<Sleeper*>(argument);
    ::fixy::futex::FutexKey const key = sleeper.futex;
    ::fixy::futex::WordAddress const address = ::fixy::futex::address_of_word(sleeper.state);
    sleeper.pointer = ThreadBlock::of_calling_thread().pointer();
    static_cast<void>(sleeper.state.exchange_acq_rel(SleeperState::asleep));
    static_cast<void>(
        ::fixy::futex::detail::wake_at(key, address, 1).expect("the kernel wakes the thread that starts a sleeper"));
    // Nobody writes this word and nobody wakes it.
    ::fixy::futex::StateWord<SleeperState> const own_state{SleeperState::asleep};
    for (;;)
        wait_while(key, own_state, SleeperState::asleep);
}

}  // namespace

core::Result<ThreadPointer, os::Errno> start_sleeper(RawThreadKey key, ::fixy::futex::FutexKey futex) noexcept {
    ThreadOptions const options{};
    Sleeper sleeper{.futex = futex};
    auto start_one = [&sleeper](StartAttributes& attributes) noexcept -> int {
        // Nobody joins the thread, so its handle has no use.
        std::uint64_t handle = 0;
        return start_thread(attributes, handle, &run_sleeper, &sleeper);
    };
    int const code = with_start_attributes(key, options, StartPolicy::inherit, AttributesCall{start_one});
    if (code != 0) return core::err(os::error_of_code(code));
    while (sleeper.state.load_acquire() != SleeperState::asleep)
        wait_while(futex, sleeper.state, SleeperState::starting);
    return sleeper.pointer;
}

}  // namespace fixy::thread::detail
