// The body of the door of the end of a thread (foundation/os/ThreadExit.h).
// This file is the one member of the archive that names
// __cxa_thread_atexit_impl of glibc.  It holds no variable.

#include <foundation/os/ThreadExit.h>

#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>

// glibc defines the registration of the destructors of the thread storage.
// <cxxabi.h> of libstdc++ declares it with the names of C++, so the door
// declares it with the names of the C library.  Its third argument is any
// address in the shared object of the destructor: glibc keeps that object
// loaded until the destructor ran.  The door gives the address of its own
// trampoline, so it names no symbol of the start files.
extern "C" int __cxa_thread_atexit_impl(void (*destructor)(void*), void* object, void* object_symbol) noexcept;

namespace foundation::os {

namespace {

// Runs the hook that the registration holds as its object.  The C library
// calls it on the ending thread.
void run_registered_hook(void* hook) noexcept { __builtin_bit_cast(ThreadExitHook, hook)(); }

}  // namespace

core::Result<core::Unit, Errno> run_at_thread_exit(ThreadExitHook hook) noexcept {
    CRUCIBLE_FATAL_INVARIANT(hook != nullptr);
    void (*const trampoline)(void*) noexcept = &run_registered_hook;
    int const code =
        __cxa_thread_atexit_impl(trampoline, __builtin_bit_cast(void*, hook), __builtin_bit_cast(void*, trampoline));
    if (code != 0) return core::err(Errno::enomem);
    return core::Unit{};
}

}  // namespace foundation::os
