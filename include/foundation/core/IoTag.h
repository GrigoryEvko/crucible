#pragma once

// The capabilities IO, Block and Nondet: the tags that show a call into the
// kernel, or a read of a source that changes from run to run, at a call site.
// IO shows that a door reads or writes outside the process, such as a file of
// /proc or /sys.  Block shows that the call can wait in the kernel.  Nondet
// shows a read of a clock, a counter or a peer.  The doors of foundation/os
// take these tags, and that layer is below foundation/effects.  So the tags
// are defined here, and foundation/effects/Effect.h gives them the names
// cap::IO, cap::Block and cap::Nondet with an alias, as it does for the
// allocation tag of foundation/core/AllocTag.h.

// The owner of the bare value atoms.  foundation/effects/Effect.h defines it,
// and the rule home admits its definition only in that header.
namespace foundation::effects::host {
struct AtomOwner;
}  // namespace foundation::effects::host

namespace foundation::core {

// The tag of a read or a write outside the process.  The contexts Bg, Init
// and Test hold it, so ::foundation::effects::IO and bg.io name this one
// type.  The tag is empty and costs nothing.
//
// The tag is an authority, so no code makes one from nothing.  The default
// constructor is private, and its one friend is the owner of the bare value
// atoms in foundation/effects/Effect.h.  The copy stays public, so a holder
// can pass the tag along.  Each constructor is user-provided, for the reason
// that foundation/core/AllocTag.h gives for the allocation tag: a trivial
// constructor lets std::bit_cast or std::start_lifetime_as build a tag with
// no access check.
class IO {
public:
    constexpr IO(IO const&) noexcept {}
    constexpr IO& operator=(IO const&) noexcept { return *this; }
    ~IO() = default;

private:
    constexpr IO() noexcept {}

    friend struct ::foundation::effects::host::AtomOwner;
};

// The tag of a call that can wait in the kernel.  The contexts Bg, Init and
// Test hold it, so ::foundation::effects::Block and bg.block name this one
// type.  The constructors follow the rule of IO above.
class Block {
public:
    constexpr Block(Block const&) noexcept {}
    constexpr Block& operator=(Block const&) noexcept { return *this; }
    ~Block() = default;

private:
    constexpr Block() noexcept {}

    friend struct ::foundation::effects::host::AtomOwner;
};

// The right to read a source of nondeterminism: a door that takes no context
// and reads a clock, a counter, a merge or a peer takes this tag.  The
// contexts with Nondet hold it, so ::foundation::effects::Nondet and
// ctx.nondet name this one type.  The constructors follow the rule of IO
// above.
class Nondet {
public:
    constexpr Nondet(Nondet const&) noexcept {}
    constexpr Nondet& operator=(Nondet const&) noexcept { return *this; }
    ~Nondet() = default;

private:
    constexpr Nondet() noexcept {}

    friend struct ::foundation::effects::host::AtomOwner;
};

}  // namespace foundation::core
