// The compile-time checks of foundation/os/ProcessPath.h.

#include <foundation/os/ProcessPath.h>

#include <foundation/core/Text.h>

#include <type_traits>

namespace foundation::os {

// The path of each named file is its fixed text, and its root is the first
// part of the path.
[[nodiscard]] consteval bool has_path(NamedFile file, core::TextView text) { return path_of(file).view() == text; }
static_assert(has_path(NamedFile::own_pagemap, "/proc/self/pagemap"));
static_assert(has_path(NamedFile::own_pid_namespace, "/proc/self/ns/pid"));
static_assert(has_path(NamedFile::null_device, "/dev/null"));
static_assert(root_of(NamedFile::own_pagemap) == ProcessRoot::proc);
static_assert(root_of(NamedFile::own_pid_namespace) == ProcessRoot::proc);
static_assert(root_of(NamedFile::null_device) == ProcessRoot::dev);

// The key of a caller path comes only from its friends: no constructor of it
// is public, and it holds no byte.
static_assert(!std::is_default_constructible_v<ProcessPathKey>);
static_assert(std::is_empty_v<ProcessPathKey>);

// The number of a PTP clock is a number of 0 to 255.
static_assert(PtpDeviceNumber::lo == 0 && PtpDeviceNumber::hi == 255);

}  // namespace foundation::os
