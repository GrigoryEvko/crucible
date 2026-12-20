// The compile-time checks of foundation/os/RootSet.h.

#include <foundation/os/RootSet.h>

#include <type_traits>

namespace foundation::os {

// The host roots take the first slots, in the order of HostRoot.
static_assert(slot_of(HostRoot::proc).raw() == 0 && slot_of(HostRoot::dev).raw() == 1);
static_assert(slot_of(HostRoot::sys).raw() == 2 && slot_of(HostRoot::tmp).raw() == 3);
static_assert(kRootSlots == kHostRoots + kMaxPlannedRoots);

// The error of each refusal is the error of an open that the refusal stands
// for.
static_assert(error_of(RootRefusal::outside_every_root) == Errno::exdev);
static_assert(error_of(RootRefusal::lacks_rights) == Errno::eacces);
static_assert(error_of(RootRefusal::root_absent) == Errno::enoent);

// A word holds a word of fewer rights, and no word holds a right that it lacks.
static_assert(holds_rights(RootRightsWord{0b111}, RootRightsWord{0b101}));
static_assert(!holds_rights(RootRightsWord{0b101}, RootRightsWord{0b010}));
static_assert(holds_rights(RootRightsWord{0b101}, RootRightsWord{}));

// The entries of a set take an entry for each slot, and refuse one more.
[[nodiscard]] consteval bool fills_each_slot() {
    RootEntries entries{};
    for (std::size_t index = 0; index < kRootSlots; ++index) {
        if (!entries.append(RootEntry{})) return false;
    }
    return entries.size() == kRootSlots && !entries.append(RootEntry{});
}
static_assert(fills_each_slot());

// A set does not copy and does not move, only RootSetDoor makes one, and a
// borrow copies and has no assignment.
static_assert(!std::is_copy_constructible_v<RootSet> && !std::is_move_constructible_v<RootSet>);
static_assert(!std::is_constructible_v<RootSet, RootPlanId, RootEntries&&>);
static_assert(std::is_copy_constructible_v<RootSetRef> && !std::is_copy_assignable_v<RootSetRef>);
static_assert(!std::is_default_constructible_v<RootSetRef>);

}  // namespace foundation::os
