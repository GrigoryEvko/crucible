// No read gives the number of an opened descriptor and leaves the descriptor
// with its number (fixy/os/Fd.h).  Two owners could else hold one number, and
// the second one would close a file of another open.  Only take gives the
// number, and it ends the opened descriptor.

#include <fixy/os/Fd.h>

namespace fs = fixy::fs;

using Opened = fs::OpenedDescriptor<fs::OpenedType::regular_file>;

namespace forge {
// A stand-in for the descriptor that a door gives.  The compiler refuses the
// read, so no fixture links, and the stand-in has no body.
[[nodiscard]] Opened const& opened() noexcept;
}  // namespace forge

int main() { return forge::opened().number() < 0 ? 1 : 0; }
