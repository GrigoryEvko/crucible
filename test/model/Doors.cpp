// The doors that a program of the model checker takes from the runtime: the futex
// door of the base, malloc and free, the checked copies of the C library, and the hooks
// for the end of a thread.  Each other call of the base that leaves the program stops the
// execution, and the report names it (test/model/Runtime.h).
//
// The link gives each call of such a function to the function of the same name with
// the prefix __wrap_ (the option --wrap of the linker).  In an execution, that
// function is an operation of the runtime.  Outside it, the function calls the first
// one through the prefix __real_.  So the link fails when a function of the base has
// a different name or different parameters.  A checked copy is the one exception: it goes
// to the copy of the base.  test/model/CMakeLists.txt gives the names.

#include "ProgramMemory.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/os/Futex.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FutexWords.h>
#include <foundation/os/MembarrierWords.h>
#include <foundation/os/Syscall.h>
#include <foundation/os/Vdso.h>

#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace core = ::foundation::core;
namespace os = ::foundation::os;
using ::fixy::futex::Deadline;
using ::fixy::futex::FutexKey;
using ::fixy::futex::FutexWord;
using ::fixy::futex::WaitEnd;
using ::fixy::futex::WordAddress;
using WaitResult = core::Result<WaitEnd, os::Errno>;
using WakeResult = core::Result<std::uint32_t, os::Errno>;
using ClockResult = core::Result<os::KernelTimespec, os::Errno>;

[[nodiscard]] WaitEnd wait_end_of(model::SleepEnd end) noexcept {
    switch (end) {
        case model::SleepEnd::word_changed:
            return WaitEnd::word_changed;
        case model::SleepEnd::interrupted:
            return WaitEnd::interrupted;
        case model::SleepEnd::deadline_passed:
            return WaitEnd::deadline_passed;
        case model::SleepEnd::woken:
        default:
            return WaitEnd::woken;
    }
}
[[nodiscard]] WaitResult wait_in_execution(FutexWord const& word, std::uint32_t expected, bool has_deadline,
                                           model::Site site) noexcept {
    model::Address const address{::fixy::futex::address_of_word(word).raw()};
    return wait_end_of(model::detail::futex_wait_(address, expected, has_deadline, site));
}
[[nodiscard]] WakeResult wake_in_execution(WordAddress word, std::uint32_t count, model::Site site) noexcept {
    return model::detail::futex_wake_(model::Address{word.raw()}, count, site);
}

// The destructor of the thread key of the base.
constinit model::Address destructor_of_key{std::uint64_t{0}};

// A zero is the good end of a registration in the C library.
[[nodiscard]] int hook_in_execution(model::ExitHook hook) noexcept {
    model::detail::add_exit_hook_(hook);
    return 0;
}

void refuse_in_execution(::fixy::TextView call) noexcept {
    if (model::detail::is_running_()) model::detail::refuse_call_(call);
}
// The base makes its one key in a start step, before the first execution, so an
// execution makes none.
void keep_destructor_of_key(model::Address destructor) noexcept {
    refuse_in_execution("pthread_key_create");
    destructor_of_key = destructor;
}
[[nodiscard]] int code_after_execution(int code) noexcept {
    refuse_in_execution("_exit");
    return code;
}
// The state of the kernel does not go back before an execution.  So an execution stops
// at each system call, apart from a write, which gives the program no state.  The report
// of a contract that does not hold is such a write.
void refuse_system_call(os::Syscall call) noexcept {
    if (call != os::Syscall::write) refuse_in_execution(core::enum_name_text(call));
}
// The wake and the two waits of a word of the process through the raw system call, as
// src/foundation/os/WakeWord.cpp makes them.  They are the calls of the futex door
// with the answers of the kernel, so the runtime takes them.  The time of a nap ends its
// wait as a deadline does.
[[nodiscard]] bool is_raw_futex(os::Syscall call, os::Word operation) noexcept {
    return model::detail::is_running_() && call == os::Syscall::futex
        && (operation.bits() == os::kFutexWakePrivate || operation.bits() == os::kFutexWaitBitsetPrivate
            || operation.bits() == os::kFutexWaitPrivate);
}
[[nodiscard]] long raw_futex_in_execution(os::Word word, os::Word operation, os::Word value, os::Word deadline,
                                          model::Site site) noexcept {
    model::Address const address{word.bits()};
    std::uint32_t const count =
        ::fixy::narrow<std::uint32_t>(value.bits()).expect("a futex word and a count of waiters have 32 bits");
    if (operation.bits() == os::kFutexWakePrivate) return model::detail::futex_wake_(address, count, site);
    switch (model::detail::futex_wait_(address, count, deadline.bits() != 0, site)) {
        case model::SleepEnd::word_changed:
            return -static_cast<long>(os::Errno::eagain);
        case model::SleepEnd::interrupted:
            return -static_cast<long>(os::Errno::eintr);
        case model::SleepEnd::deadline_passed:
            return -static_cast<long>(os::Errno::etimedout);
        case model::SleepEnd::woken:
        default:
            return 0;
    }
}
// The expedited barrier of the process.  The registration for it is not one, so the program
// registers before its first execution, when it mints its fence.
[[nodiscard]] bool is_process_barrier(os::Syscall call, os::Word command) noexcept {
    return model::detail::is_running_() && call == os::Syscall::membarrier
        && command.bits() == os::kMembarrierPrivateExpedited;
}
[[nodiscard]] long run_barrier_in_execution(model::Site site) noexcept {
    model::detail::run_process_barrier_(site);
    return 0;
}
// The size of a checked copy into an object of capacity bytes.
[[nodiscard]] std::size_t size_that_fits(std::size_t size, std::size_t capacity) noexcept {
    if (size > capacity) ::fixy::fatal("a copy of {} bytes does not fit into an object of {} bytes", size, capacity);
    return size;
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[linker-wraps]: the option --wrap of the linker names its functions with a prefix that C++ reserves, and malloc speaks in raw addresses")

namespace {

[[nodiscard]] void* take_in_execution(std::size_t size, std::size_t alignment) noexcept {
    return reinterpret_cast<void*>(model::detail::take_block_(size, alignment).raw());
}

}  // namespace

#define CRUCIBLE_MODEL_JOIN_(prefix, name) prefix##name
#define CRUCIBLE_MODEL_JOIN(prefix, name) CRUCIBLE_MODEL_JOIN_(prefix, name)
#define CRUCIBLE_MODEL_REAL(name) CRUCIBLE_MODEL_JOIN(__real_, name)
// The declaration and the head of the definition of the function that the program calls in
// the place of name.
#define CRUCIBLE_MODEL_REPLACE(result, name, parameters) \
    extern "C" result CRUCIBLE_MODEL_JOIN(__wrap_, name) \
    parameters noexcept;                                 \
    result CRUCIBLE_MODEL_JOIN(__wrap_, name)            \
    parameters noexcept
// The same, with the declaration of the first function of name.
#define CRUCIBLE_MODEL_WRAP(result, name, parameters)    \
    extern "C" result CRUCIBLE_MODEL_JOIN(__real_, name) \
    parameters noexcept;                                 \
    CRUCIBLE_MODEL_REPLACE(result, name, parameters)
#define CRUCIBLE_MODEL_SITE \
    model::Site { model::address_of(__builtin_return_address(0)).raw() }

CRUCIBLE_MODEL_WRAP(WaitResult, CRUCIBLE_MODEL_WAIT_ON,
                    (FutexKey key, FutexWord const& word, std::uint32_t expected, core::Option<Deadline> deadline)) {
    return model::detail::is_running_()
             ? wait_in_execution(word, expected, deadline.is_some(), CRUCIBLE_MODEL_SITE)
             : CRUCIBLE_MODEL_REAL(CRUCIBLE_MODEL_WAIT_ON)(key, word, expected, std::move(deadline));
}
CRUCIBLE_MODEL_WRAP(WakeResult, CRUCIBLE_MODEL_WAKE_AT, (FutexKey key, WordAddress address, std::uint32_t count)) {
    return model::detail::is_running_() ? wake_in_execution(address, count, CRUCIBLE_MODEL_SITE)
                                        : CRUCIBLE_MODEL_REAL(CRUCIBLE_MODEL_WAKE_AT)(key, address, count);
}
CRUCIBLE_MODEL_WRAP(WakeResult, CRUCIBLE_MODEL_WAKE_WAITERS,
                    (FutexKey key, FutexWord const& word, std::uint32_t count)) {
    return model::detail::is_running_()
             ? wake_in_execution(::fixy::futex::address_of_word(word), count, CRUCIBLE_MODEL_SITE)
             : CRUCIBLE_MODEL_REAL(CRUCIBLE_MODEL_WAKE_WAITERS)(key, word, count);
}

CRUCIBLE_MODEL_WRAP(void*, malloc, (std::size_t size)) {
    return model::detail::is_running_() ? take_in_execution(size, alignof(std::max_align_t))
                                        : CRUCIBLE_MODEL_REAL(malloc)(size);
}
CRUCIBLE_MODEL_WRAP(void*, aligned_alloc, (std::size_t alignment, std::size_t size)) {
    return model::detail::is_running_() ? take_in_execution(size, alignment)
                                        : CRUCIBLE_MODEL_REAL(aligned_alloc)(alignment, size);
}
// A size that wraps becomes one that no execution has room for.
CRUCIBLE_MODEL_WRAP(void*, calloc, (std::size_t count, std::size_t size)) {
    return model::detail::is_running_()
             ? __builtin_memset(take_in_execution(::fixy::saturating_mul(count, size), alignof(std::max_align_t)), 0,
                                ::fixy::saturating_mul(count, size))
             : CRUCIBLE_MODEL_REAL(calloc)(count, size);
}
// The free of the C library does nothing for a null pointer.
CRUCIBLE_MODEL_WRAP(void, free, (void* block)) {
    return CRUCIBLE_MODEL_REAL(free)(
        model::detail::release_block_(model::address_of(block), CRUCIBLE_MODEL_SITE) ? nullptr : block);
}

// The checked headers of the C library call these functions, whose code has no
// instrumentation.  The memcpy, memmove and memset of the base have it
// (src/foundation/os/Memory.cpp).  So each copy that fits goes to them, and one that
// does not fit ends the process, as in the C library.  No wrap calls the function of the
// C library, so no program of the model checker imports it.
#define CRUCIBLE_MODEL_CHECKED(name, plain, Source)                                                          \
    CRUCIBLE_MODEL_REPLACE(void*, name, (void* to, Source source, std::size_t size, std::size_t capacity)) { \
        return plain(to, source, size_that_fits(size, capacity));                                            \
    }
CRUCIBLE_MODEL_CHECKED(__memcpy_chk, __builtin_memcpy, void const*)
CRUCIBLE_MODEL_CHECKED(__memmove_chk, __builtin_memmove, void const*)
CRUCIBLE_MODEL_CHECKED(__memset_chk, __builtin_memset, int)

// The destructor of a thread key runs at the end of the fiber that gave the key a value.
// A program that gives the key two values in one thread gets two runs, and the door of the
// base then finds no hook at the second one.
CRUCIBLE_MODEL_WRAP(int, pthread_key_create, (unsigned int* key, void (*destructor)(void*))) {
    return (keep_destructor_of_key(model::Address{reinterpret_cast<std::uint64_t>(destructor)}),
            CRUCIBLE_MODEL_REAL(pthread_key_create)(key, destructor));
}
CRUCIBLE_MODEL_WRAP(int, pthread_setspecific, (unsigned int key, void const* value)) {
    return model::detail::is_running_()
             ? hook_in_execution(model::ExitHook{.call = destructor_of_key, .argument = model::address_of(value)})
             : CRUCIBLE_MODEL_REAL(pthread_setspecific)(key, value);
}

// The one function under each raw system call of the base.
CRUCIBLE_MODEL_WRAP(long, CRUCIBLE_MODEL_ISSUE,
                    (os::Syscall call, os::Word first, os::Word second, os::Word third, os::Word fourth, os::Word fifth,
                     os::Word sixth)) {
    return is_raw_futex(call, second) ? raw_futex_in_execution(first, second, third, fourth, CRUCIBLE_MODEL_SITE)
         : is_process_barrier(call, first)
             ? run_barrier_in_execution(CRUCIBLE_MODEL_SITE)
             : (refuse_system_call(call),
                CRUCIBLE_MODEL_REAL(CRUCIBLE_MODEL_ISSUE)(call, first, second, third, fourth, fifth, sixth));
}

// The other functions of the base and of the C library that take state from outside
// the program, or that put state there.
#define CRUCIBLE_MODEL_REFUSED(result, name, shown, parameters, arguments)        \
    CRUCIBLE_MODEL_WRAP(result, name, parameters) {                               \
        return (refuse_in_execution(shown), CRUCIBLE_MODEL_REAL(name) arguments); \
    }
CRUCIBLE_MODEL_REFUSED(core::Option<ClockResult>, CRUCIBLE_MODEL_READ_VDSO_CLOCK, "read_vdso_clock",
                       (std::int32_t clock), (clock))
CRUCIBLE_MODEL_REFUSED(ClockResult, CRUCIBLE_MODEL_READ_KERNEL_CLOCK, "read_kernel_clock", (std::int32_t clock),
                       (clock))
CRUCIBLE_MODEL_WRAP(void, _exit, (int code)) { return CRUCIBLE_MODEL_REAL(_exit)(code_after_execution(code)); }
CRUCIBLE_MODEL_REFUSED(int, pthread_create, "pthread_create",
                       (pthread_t * thread, pthread_attr_t const* attributes, void* (*entry)(void*), void* argument),
                       (thread, attributes, entry, argument))
CRUCIBLE_MODEL_REFUSED(int, pthread_atfork, "pthread_atfork", (void (*before)(), void (*parent)(), void (*child)()),
                       (before, parent, child))
// The base calls it only in a process with no free thread key.
CRUCIBLE_MODEL_REFUSED(int, __cxa_thread_atexit_impl, "__cxa_thread_atexit_impl",
                       (void (*destructor)(void*), void const* object, void* object_symbol),
                       (destructor, object, object_symbol))
CRUCIBLE_MODEL_REFUSED(pid_t, fork, "fork", (), ())
CRUCIBLE_MODEL_REFUSED(int, kill, "kill", (pid_t process, int number), (process, number))
CRUCIBLE_MODEL_REFUSED(void*, dlopen, "dlopen", (char const* name, int mode), (name, mode))
CRUCIBLE_MODEL_REFUSED(int, atexit, "atexit", (void (*hook)()), (hook))
CRUCIBLE_MODEL_REFUSED(int, at_quick_exit, "at_quick_exit", (void (*hook)()), (hook))

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The release of a block of the heap asks the allocator of the sanitizer for the owner and the
// size of the block (src/foundation/os/Heap.cpp).  The runtime of the checker has no such
// allocator.  A block with no owner leaves out only the compare of the two sizes.  The hooks
// take the address as a number, which goes in the same register.
extern "C" {
int __sanitizer_get_ownership(std::uintptr_t storage) noexcept;
std::size_t __sanitizer_get_allocated_size(std::uintptr_t storage) noexcept;
[[gnu::visibility("default")]] int __sanitizer_get_ownership(std::uintptr_t /*storage*/) noexcept { return 0; }
[[gnu::visibility("default")]] std::size_t __sanitizer_get_allocated_size(std::uintptr_t /*storage*/) noexcept {
    return 0;
}
}
