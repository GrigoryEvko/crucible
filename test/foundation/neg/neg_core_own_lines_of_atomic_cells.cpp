// A second thread can write an atomic cell at any time.  The store back of an old value
// would end that write, so the door takes no view of such cells.

#include <foundation/core/Atomic.h>
#include <foundation/core/OwnLines.h>

#include <cstdint>

namespace {

struct CellsBrand final {};
using Cells = ::foundation::core::ViewMut<::foundation::core::Atomic<std::uint64_t>, CellsBrand>;

[[maybe_unused]] void take(Cells&& cells) noexcept { ::foundation::core::own_lines(static_cast<Cells&&>(cells)); }

}  // namespace

int main() { return 0; }
