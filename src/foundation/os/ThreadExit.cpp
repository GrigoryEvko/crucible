// The body of the door of the end of a thread (foundation/os/ThreadExit.h).
// This file is the one member of the archive that names pthread_key_create,
// pthread_setspecific and __cxa_thread_atexit_impl of the C library.  It holds no
// variable: the state of the door is the process-wide thread_exit_door and the
// thread_exit_bits of each thread in the header.

#include <foundation/os/ThreadExit.h>

#include <foundation/Platform.h>
#include <foundation/StartOrder.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/os/Errno.h>
#include <foundation/reflect/EnumName.h>

#include <cstddef>
#include <cstdint>

// The C library defines the two calls of its thread keys.  The rule table gives
// <pthread.h> to the thread door of fixy, so this door declares them with the
// names of the C library.  pthread_key_t of glibc is an unsigned int.
extern "C" int pthread_key_create(unsigned int* key, void (*destructor)(void*)) noexcept;
extern "C" int pthread_setspecific(unsigned int key, void const* value) noexcept;
// The registration of a destructor of thread storage.  The C library keeps the
// object as an opaque address.  The third argument is any address in the library
// of the destructor, which then stays loaded until the destructor ran.
extern "C" int __cxa_thread_atexit_impl(void (*destructor)(void*), void const* object, void* object_symbol) noexcept;

namespace foundation::os {

namespace {

static_assert(sizeof(unsigned int) == sizeof(std::uint32_t));
static_assert(::foundation::reflect::enum_count<ThreadExitPlace> == kThreadExitPlaces);
static_assert(kThreadExitPlaces <= 6, "the two bits of a registration stand above the bits of the places");

// The C library calls run_exit_of_thread at the end of the thread with no record.
constexpr std::uint8_t kIsArmed = std::uint8_t{1} << 6;
// The C library calls run_exit_of_thread at the end of the thread with the record.
constexpr std::uint8_t kHoldsRecord = std::uint8_t{1} << 7;
constexpr std::uint8_t kPlaceBits = (std::uint8_t{1} << kThreadExitPlaces) - 1;

[[nodiscard]] constexpr std::uint8_t bit_of(ThreadExitPlace place) noexcept {
    return core::wrapping_narrow<std::uint8_t>(1U << static_cast<std::uint8_t>(place));
}

void set_bits(std::uint8_t bits) noexcept {
    detail::thread_exit_bits = core::wrapping_narrow<std::uint8_t>(detail::thread_exit_bits | bits);
}
void clear_bits(std::uint8_t bits) noexcept {
    detail::thread_exit_bits = core::wrapping_narrow<std::uint8_t>(detail::thread_exit_bits & ~bits);
}

// Runs the hook of each place whose bit is set, in the order of the places.  A
// hook that registers a place adds it to this walk.  Complexity: one call for each
// registered place.
void run_waiting_hooks() noexcept {
    for (;;) {
        std::uint8_t const waiting = detail::thread_exit_bits & kPlaceBits;
        if (waiting == 0) return;
        int const place = __builtin_ctz(waiting);
        clear_bits(core::wrapping_narrow<std::uint8_t>(1U << place));
        detail::thread_exit_door.hooks[place].load_acquire()();
    }
}

// The end of the thread for the C library, which calls it on the ending thread with
// the value of the registration: the address of the door, or the one of a record.
// The bits of the registration clear after the hooks, so a registration of a hook
// in this walk asks the C library for nothing.  They clear before the record, whose
// call can be the last access of the thread to memory of a different thread.  A
// thread can have two such calls (the process with no free key).  The first one
// runs the hooks, and the second one finds none.
void run_exit_of_thread(void* value) noexcept {
    run_waiting_hooks();
    bool const is_record = value != static_cast<void const*>(&detail::thread_exit_door);
    clear_bits(is_record ? kIsArmed | kHoldsRecord : kIsArmed);
    if (is_record) (*static_cast<core::ErasedCall const*>(value))();
}

// Makes the key of the door when it has none, and gives false when the C library
// has no free key.  A thread that loses the exchange leaves its key with no use
// (the key).  Complexity: one load with a key, else linear in the keys of the
// process.
[[nodiscard]] bool try_make_key() noexcept {
    core::Atomic<std::uint32_t>& word = detail::thread_exit_door.key_word;
    if (word.load_acquire() != 0) return true;
    unsigned int key = 0;
    if (::pthread_key_create(&key, &run_exit_of_thread) != 0) return word.load_acquire() != 0;
    static_cast<void>(word.cas_acq_rel(std::uint32_t{0}, key + 1));
    return true;
}

// The start step of the key.  With no free key, the door stays with none, and each
// registration of a thread asks again.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::thread_exit_key))]] void
make_thread_exit_key_at_start() noexcept {
    static_cast<void>(try_make_key());
}

// Asks the C library to call run_exit_of_thread with the value at the end of the
// calling thread.  The key is valid, so the one refusal of its value is ENOMEM.
// With no free key, the registration of a destructor of thread storage takes its
// place, and that one ends the process when it gets no memory.
[[nodiscard]] core::Result<core::Unit, Errno> register_exit(void const* value) noexcept {
    if (!try_make_key()) [[unlikely]] {
        int const code =
            __cxa_thread_atexit_impl(&run_exit_of_thread, value, __builtin_bit_cast(void*, &run_exit_of_thread));
        if (code != 0) return core::err(Errno::enomem);
        return core::Unit{};
    }
    unsigned int const key = detail::thread_exit_door.key_word.load_acquire() - 1;
    if (::pthread_setspecific(key, value) != 0) return core::err(Errno::enomem);
    return core::Unit{};
}

}  // namespace

core::Result<core::Unit, Errno> run_at_thread_exit(ThreadExitPlace place, ThreadExitHook hook) noexcept {
    CRUCIBLE_FATAL_INVARIANT(hook != nullptr);
    detail::thread_exit_door.hooks[static_cast<std::size_t>(place)].store_release(hook);
    set_bits(bit_of(place));
    // The call with the record runs the hooks too, and a second value would replace it.
    if ((detail::thread_exit_bits & (kIsArmed | kHoldsRecord)) != 0) return core::Unit{};
    CRUCIBLE_TRY(armed, register_exit(&detail::thread_exit_door));
    static_cast<void>(armed);
    set_bits(kIsArmed);
    return core::Unit{};
}

bool has_hook_at_thread_exit(ThreadExitPlace place) noexcept {
    std::uint8_t const bits = detail::thread_exit_bits;
    return (bits & bit_of(place)) != 0 && (bits & (kIsArmed | kHoldsRecord)) != 0;
}

core::Result<core::Unit, Errno> run_last_at_thread_exit(core::ErasedCall const& record) noexcept {
    CRUCIBLE_FATAL_INVARIANT(record.holds_call());
    if ((detail::thread_exit_bits & kHoldsRecord) != 0) return core::err(Errno::ebusy);
    CRUCIBLE_TRY(armed, register_exit(__builtin_addressof(record)));
    static_cast<void>(armed);
    set_bits(kHoldsRecord);
    return core::Unit{};
}

void run_refused_hooks_now() noexcept {
    if ((detail::thread_exit_bits & (kIsArmed | kHoldsRecord)) == 0) run_waiting_hooks();
}

void run_hooks_between_bodies() noexcept { run_waiting_hooks(); }

}  // namespace foundation::os
