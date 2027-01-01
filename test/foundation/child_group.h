#pragma once

// A child group of the cgroup of a test process, with no process in it.  The kernel writes the file cgroup.events of
// such a group at once when the group freezes.  So a test gets an event of the kernel with no limit and no right
// of root.  A host whose group belongs to another user refuses the folder.

#include <fixy/Core.h>

namespace test_child_group {

// Makes the folder of the group.  False when the host refuses it.
[[nodiscard]] bool make_group(fixy::TextView folder) noexcept;

// Freezes the group whose file cgroup.freeze has the path.
[[nodiscard]] bool freeze_group(fixy::TextView file) noexcept;

// Removes the folder of a group with no process.
[[nodiscard]] bool remove_group(fixy::TextView folder) noexcept;

}  // namespace test_child_group
