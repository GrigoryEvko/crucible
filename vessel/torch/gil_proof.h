#pragma once

// GilHeld: the proof that the calling thread holds the GIL of the Python interpreter.
//
// A function that reads a value that the GIL guards takes the proof by reference.  So its
// signature tells what it needs, and a caller with no proof does not compile.
//
// The two doors
//   mint_gil_held of gil_held.h asks the interpreter, for an entry that any caller can reach.
//
//   GilEntry of gil_cell.h asks nothing, for a function that only CPython calls, such as a
//   method of an extension module.  CPython holds the GIL at each such call.
//
// The interpreter
//   The proof is sound for an interpreter with a GIL.  A free-threaded interpreter runs Python
//   threads at the same time, so the Python side calls no GIL entry in it (is_gil_enabled of
//   crucible_native.py), and the replay module refuses its import there.
//
// The proof
//   GilHeld holds nothing.  It does not copy, and no byte makes one (byte_seal).  The marks
//   thread_bound and not_shareable keep it on the thread that made it, also behind a
//   reference.  The proof lives in the frame of the entry that made it, and no code of this
//   tree releases the GIL.  A kernel of PyTorch and code of a program can release it, and they
//   take it back before they return.  So the proof holds for each step of our own code, and
//   another thread can run inside of such a call.
//
// This header declares no symbol of the interpreter, so a unit with Python.h can include it.

#include <fixy/Core.h>
#include <foundation/ByteSeal.h>
#include <foundation/Transfer.h>

namespace crucible::vessel {

// The function that CPython calls for a function of an extension module (gil_cell.h).
template <auto Body>
struct GilEntry;

// An Option of GilHeld needs the full class, so the friend declaration of the
// mint deduces its return type, and the definition in gil_held.h gives it.
class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] GilHeld {
public:
    GilHeld(GilHeld&&) noexcept = default;
    GilHeld(const GilHeld&) = delete("a proof of the GIL names one call of one thread");
    GilHeld& operator=(const GilHeld&) = delete("a proof of the GIL names one call of one thread");
    GilHeld& operator=(GilHeld&&) = delete("a proof of the GIL names one call of one thread");
    ~GilHeld() = default;

private:
    constexpr GilHeld() noexcept = default;
    friend auto mint_gil_held() noexcept;
    template <auto Body>
    friend struct GilEntry;

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

}  // namespace crucible::vessel
