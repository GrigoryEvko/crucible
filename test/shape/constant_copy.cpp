// The probes of a run that a copy of a constant count stores and the next one loads.
//
// test/shape/check_constant_copy.py compiles this unit with its own command of the compile
// database, and it reads the loads and the stores of the frame of each probe.  Each probe
// copies an item into its frame and then out of it, as a pop of a ring and its caller do.
// The pieces of the copy do not overlap (CopyPiece of foundation/core/MemoryForms.h), so each
// load of the frame finds its bytes in one store.  relay_by_compiler copies an item of 28 bytes
// as the compiler likes.  It is the control: the check must see its overlap.
//
// Each probe is [[gnu::used]] and [[gnu::noinline]], so the compiler emits it, and it is
// static, so its name stays in this unit.

#include <foundation/core/Array.h>
#include <foundation/core/MemoryRuns.h>

#include <cstddef>
#include <cstdint>

namespace crucible::shape {

using ::foundation::os::RunRelation;

template <std::size_t Bytes>
using Words = ::foundation::core::FixedArray<std::uint32_t, Bytes / sizeof(std::uint32_t)>;

// A call that can read and write its item, so the item stands in the frame between the two
// copies of a probe.
template <class Item>
[[gnu::noipa]] void show(Item&) noexcept {}

// One copy into the frame and one out of it.
template <std::size_t Bytes, RunRelation Relation>
[[gnu::always_inline]] inline void relay(Words<Bytes>& target, Words<Bytes> const& source) noexcept {
    Words<Bytes> held{};
    ::foundation::os::copy_fixed<Bytes, Relation>(&held, &source);
    show(held);
    ::foundation::os::copy_fixed<Bytes, Relation>(&target, &held);
}

[[gnu::used, gnu::noinline]] static void relay_24_apart(Words<24>& target, Words<24> const& source) noexcept {
    relay<24, RunRelation::apart>(target, source);
}
[[gnu::used, gnu::noinline]] static void relay_24_overlap(Words<24>& target, Words<24> const& source) noexcept {
    relay<24, RunRelation::may_overlap>(target, source);
}
[[gnu::used, gnu::noinline]] static void relay_28_apart(Words<28>& target, Words<28> const& source) noexcept {
    relay<28, RunRelation::apart>(target, source);
}
[[gnu::used, gnu::noinline]] static void relay_40_apart(Words<40>& target, Words<40> const& source) noexcept {
    relay<40, RunRelation::apart>(target, source);
}
[[gnu::used, gnu::noinline]] static void relay_48_apart(Words<48>& target, Words<48> const& source) noexcept {
    relay<48, RunRelation::apart>(target, source);
}
[[gnu::used, gnu::noinline]] static void relay_56_overlap(Words<56>& target, Words<56> const& source) noexcept {
    relay<56, RunRelation::may_overlap>(target, source);
}

// An item of 28 bytes whose copy is the one of the compiler: two registers of 16 bytes.
struct PlainItem final {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    std::uint32_t third = 0;
    std::uint32_t fourth = 0;
    std::uint32_t fifth = 0;
    std::uint32_t sixth = 0;
    std::uint32_t seventh = 0;
};

[[gnu::used, gnu::noinline]] static void relay_by_compiler(PlainItem& target, PlainItem const& source) noexcept {
    PlainItem held = source;
    show(held);
    target = held;
}

}  // namespace crucible::shape
