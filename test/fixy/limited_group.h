#pragma once

// Two nested cgroups of a test under the group of the service manager of its user, each with a limit of its own.  The
// limit is memory.high, which slows the group down and ends no process.  The kernel counts each hit of it in
// memory.events.local, as it counts a hit of memory.max.

#include <fixy/Core.h>

#include <cstdint>

namespace test_limited_group {

// Makes the outer and the inner group.  False on a host that refuses them, or that lets no child of this process enter
// them.
[[nodiscard]] bool make_groups() noexcept;
// Ends the groups, which hold no process.
void remove_groups() noexcept;
// Ends the empty groups of each test whose process is gone.  A test that a signal ends leaves its groups, and the kernel
// looks at each of them when it takes memory back.
void remove_groups_of_ended_tests() noexcept;
// Lets a child make its groups and end, and ends the groups of ended tests.  True when the groups of the child are gone.
[[nodiscard]] bool can_remove_groups_of_ended_child() noexcept;

// Moves the calling process into the inner group.
[[nodiscard]] bool enter_inner_group() noexcept;

// Moves the calling process into the inner group and gives it a view of the cgroups whose root is that group, as a
// container has one.  So the process sees no limit above it, also when the group of its user has one.  Then it goes into
// a new group below that root, and GroupLevel::inner names this group from then on.  No call reaches the outer group any
// more.  The process has one thread.  False on a host that refuses a user namespace.
[[nodiscard]] bool enter_own_view() noexcept;
// True when a child of this process can do that.
[[nodiscard]] bool can_child_enter_own_view() noexcept;

// Which group a call names.
enum class GroupLevel : std::uint8_t {
    inner,
    outer,
};

// Sets the limit of the group to its present use and so many bytes more, or ends the limit.
[[nodiscard]] bool limit_group(GroupLevel level, std::uint64_t bytes_more) noexcept;
[[nodiscard]] bool open_group(GroupLevel level) noexcept;
// Lets the group use no more swap.  At a limit, the kernel moves pages to the swap too, and count_offered_pages does not
// count the offer of such a page.  A process that writes more than the limit all the time then sleeps up to two seconds
// at a write, because the kernel finds no page to take.
[[nodiscard]] bool take_swap_from_group(GroupLevel level) noexcept;

// The hits of the limit of the group since its start.
[[nodiscard]] std::uint64_t count_hits(GroupLevel level) noexcept;
// The pages that the processes of the group offered to the kernel since its start.
[[nodiscard]] std::uint64_t count_offered_pages(GroupLevel level) noexcept;

// What ends the writes of touch_fresh_bytes.
enum class LastWrite : std::uint8_t {
    // The last page of the map.
    of_all_bytes,
    // The shortage that the memory helper tells (process_shortage of foundation/alloc/Purge.h), or the last page.
    before_shortage,
};

// Maps fresh memory, writes its pages one after the other, and ends the map.  It looks for the shortage before each 64
// pages.  The kernel lets a thread wait for up to two seconds when a group is far over its limit, so a caller that wants
// one hit stops soon after it.
void touch_fresh_bytes(std::uint64_t bytes, LastWrite last) noexcept;

}  // namespace test_limited_group
