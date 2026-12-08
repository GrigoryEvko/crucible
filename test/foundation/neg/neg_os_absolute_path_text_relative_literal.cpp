// An AbsolutePathText starts with "/".  The kernel reads a relative path from
// the current directory of the process, so the build refuses the literal.

#include <foundation/os/PathText.h>

namespace {

[[nodiscard]] std::size_t size_of(::foundation::os::AbsolutePathText<32> const& path) noexcept { return path.size(); }

}  // namespace

int main() { return size_of("sys/devices") == 0 ? 1 : 0; }
