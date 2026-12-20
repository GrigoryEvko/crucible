// The compile-time checks of foundation/os/ProcessPath.h.

#include <foundation/os/ProcessPath.h>

#include <foundation/core/Text.h>

#include <type_traits>

namespace foundation::os {

// The part of each named file is its fixed text beneath its host root, with
// no slash at its start, so an open reads it relative to the number of the
// root.
[[nodiscard]] consteval bool has_part(NamedFile file, core::TextView text) { return part_of(file).view() == text; }
static_assert(has_part(NamedFile::own_pagemap, "self/pagemap"));
static_assert(has_part(NamedFile::own_pid_namespace, "self/ns/pid"));
static_assert(has_part(NamedFile::null_device, "null"));
static_assert(root_of(NamedFile::own_pagemap) == HostRoot::proc);
static_assert(root_of(NamedFile::own_pid_namespace) == HostRoot::proc);
static_assert(root_of(NamedFile::null_device) == HostRoot::dev);

// The key of a caller path comes only from its friends: no constructor of it
// is public, and it holds no byte.
static_assert(!std::is_default_constructible_v<ProcessPathKey>);
static_assert(std::is_empty_v<ProcessPathKey>);

// The number of a PTP clock is a number of 0 to 255.
static_assert(PtpDeviceNumber::lo == 0 && PtpDeviceNumber::hi == 255);

}  // namespace foundation::os
