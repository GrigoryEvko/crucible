// An AbsoluteCText starts with "/".  The kernel reads a relative text from
// the current directory of the process, so the build refuses the literal.

#include <foundation/os/PathText.h>

namespace {

[[nodiscard]] std::size_t size_of(::foundation::os::AbsoluteCText path) noexcept { return path.view().size(); }

}  // namespace

int main() { return size_of("proc/self/stat") == 0 ? 1 : 0; }
