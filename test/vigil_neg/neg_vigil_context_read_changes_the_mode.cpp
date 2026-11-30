// Negative-compile test.  This file must fail to compile.
//
// Code that holds a Vigil, such as the record path, takes the context of the
// Vigil and deactivates it while the Vigil replays.  The doors of a context take
// no key, so a mutable name of the context is the capability of a change of
// its mode.  Vigil::context() gives a reference to const, so the call does not
// compile.

#include <crucible/Vigil.h>

#include <crucible/CrucibleContext.h>

void deactivate_through_the_read(crucible::Vigil& vigil) noexcept;

void deactivate_through_the_read(crucible::Vigil& vigil) noexcept { vigil.context().deactivate(); }
