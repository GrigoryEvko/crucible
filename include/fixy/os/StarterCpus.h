#pragma once

// The CPUs that a thread with a place can give to what it starts.
//
//   widen_own_mask(now)   the CPUs that the calling thread could use without its place
//   WideMaskScope         gives the calling thread these CPUs until the end of the scope
//
// The thread door gives a thread that talks the CPUs of one L3 group
// (fixy/concurrent/ThreadPlaces.h).  This mask is for that thread alone.  A pipeline, a pin
// or a program that the thread starts lives by its own rule, so it begins from the CPUs that
// the starter of the thread could use.  For a thread with no place, and for a thread whose
// mask other code changed after its start, the mask of the thread counts.
//
// The kernel gives a child process the mask of the thread that starts it.  So the door that
// starts a program (fixy/os/Process.h) holds a WideMaskScope for the time of the start.
//
// The bodies are in src/fixy/os/ThreadTasks.cpp, beside the place of the calling thread.

#include <foundation/algebra/lattices/AffinityLattice.h>

namespace fixy::thread {

// The CPUs that the calling thread could use without its place, when now is its mask.
// Complexity: one compare of two masks, and no system call.
[[nodiscard]] ::foundation::algebra::lattices::AffinityMask
widen_own_mask(::foundation::algebra::lattices::AffinityMask const& now) noexcept;

// While the object lives, the calling thread has the CPUs that it could use without its
// place.  The end gives it the mask of its place again.  The object does nothing for a
// thread with no place.  Complexity: no system call for such a thread, else at most five.
class [[nodiscard]] WideMaskScope final {
public:
    WideMaskScope() noexcept;
    WideMaskScope(WideMaskScope const&) = delete("the thread gets the mask of its place back one time");
    WideMaskScope& operator=(WideMaskScope const&) = delete("the thread gets the mask of its place back one time");
    ~WideMaskScope();

private:
    bool is_wide_ = false;
};

}  // namespace fixy::thread
