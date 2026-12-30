// The door of an open that makes its file reads no type, because such an open
// makes a regular file (fixy/os/Fd.h).  This call names the number 3, which no
// such open gave, so it would get the type of a regular file with no check.
// Only FileDoor calls the door, with the flags of its open.

#include <fixy/Core.h>
#include <fixy/os/Fd.h>

#include <utility>

namespace fs = fixy::fs;
namespace os = foundation::os;

using Regular = fs::OpenedDescriptor<fs::OpenedType::regular_file>;

int main() {
    fixy::Result<int, os::Errno> const named{3};
    auto const own = [](Regular opened) noexcept { return std::move(opened).take(); };
    return fs::detail::OpenedDescriptorDoor::admit_new_file<os::kOpenCreate | os::kOpenExclusive>(named, own).is_ok()
             ? 0
             : 1;
}
