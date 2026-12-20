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
// trampoline, so it names no symbol of the start files.  The C library keeps
// the object as an opaque address and writes nothing through it, and each
// trampoline of the door only reads it, so the door declares it as a pointer
// to const.
extern "C" int __cxa_thread_atexit_impl(void (*destructor)(void*), void const* object, void* object_symbol) noexcept;

namespace foundation::os {

namespace {

// Runs the hook that the registration holds as its object.  The C library
// calls it on the ending thread.
void run_registered_hook(void* hook) noexcept { __builtin_bit_cast(ThreadExitHook, hook)(); }

// Calls the function of the record that the registration holds as its
// object, with the address of the record (the record of
// foundation/os/ThreadExit.h).  The two reads come before the call, so the
// call can end the record.
void run_registered_record(void* record) noexcept {
    ThreadExitRecord const& held = *static_cast<ThreadExitRecord const*>(record);
    void (*const call)(core::ErasedAddress argument) noexcept = held.call;
    core::ErasedAddress const argument = held.argument;
    call(argument);
}

// Registers the trampoline with its object.  The third argument names the
// shared object of the trampoline, so the C library keeps this library
// loaded until the trampoline ran.
[[nodiscard]] core::Result<core::Unit, Errno> register_trampoline(void (*trampoline)(void*) noexcept,
                                                                  void const* object) noexcept {
    int const code = __cxa_thread_atexit_impl(trampoline, object, __builtin_bit_cast(void*, trampoline));
    if (code != 0) return core::err(Errno::enomem);
    return core::Unit{};
}

}  // namespace

core::Result<core::Unit, Errno> run_at_thread_exit(ThreadExitHook hook) noexcept {
    CRUCIBLE_FATAL_INVARIANT(hook != nullptr);
    return register_trampoline(&run_registered_hook, __builtin_bit_cast(void*, hook));
}

core::Result<core::Unit, Errno> run_at_thread_exit(ThreadExitRecord const& record) noexcept {
    CRUCIBLE_FATAL_INVARIANT(record.call != nullptr);
    return register_trampoline(&run_registered_record, static_cast<void const*>(__builtin_addressof(record)));
}

}  // namespace foundation::os
