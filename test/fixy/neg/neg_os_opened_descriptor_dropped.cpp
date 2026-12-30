// An opened descriptor is linear and owes its consume (fixy/os/Fd.h).  This
// function reads that the open passed, and it gives the number to no Handle,
// so the descriptor would stay open for the life of the process.

#include <fixy/Core.h>
#include <fixy/os/Fd.h>

namespace fs = fixy::fs;

using Opened = fixy::Result<fs::OpenedDescriptor<fs::OpenedType::regular_file>, foundation::os::Errno>;

namespace {
[[nodiscard]] bool has_opened(Opened opened) noexcept { return opened.is_ok(); }
}  // namespace

namespace forge {
// A stand-in for the result of an open.  The compiler refuses the function
// above, so no fixture links, and the stand-in has no body.
[[nodiscard]] Opened opened() noexcept;
}  // namespace forge

int main() { return has_opened(forge::opened()) ? 0 : 1; }
