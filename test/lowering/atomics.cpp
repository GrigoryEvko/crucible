// The lowering probe of the atomic cells of the base: an add, an exchange
// and a compare-and-swap of a word of 64 bits (foundation/core/Atomic.h), and
// the acquire load, the release store and the compare-and-swap of the cell of
// 16 bytes (foundation/os/WideAtomic.h).  The floor of aarch64 is Armv8.1-A
// with LSE, so each operation there is one instruction in line, with no
// outline atomic of the support library.  The cell of 16 bytes writes lock
// cmpxchg16b in line at x86-64 v2 and above, and it is the lock form at
// x86-64, so no level calls libatomic (test/lowering/check_lowering.py).

#include <foundation/core/Atomic.h>
#include <foundation/os/WideAtomic.h>

#include <cstdint>

namespace lowering {

using Cell = ::foundation::core::Atomic<std::uint64_t>;

// A value of two words, such as a pointer with a count of its generation.
struct WidePair {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

using WideCell = ::foundation::os::WideAtomic<WidePair>;

std::uint64_t add_to_cell(Cell& cell, std::uint64_t delta) noexcept;
std::uint64_t swap_cell(Cell& cell, std::uint64_t value) noexcept;
bool replace_cell(Cell& cell, std::uint64_t expected, std::uint64_t desired) noexcept;
WidePair load_wide_cell(WideCell const& cell) noexcept;
void store_wide_cell(WideCell& cell, WidePair value) noexcept;
bool replace_wide_cell(WideCell& cell, WidePair expected, WidePair desired) noexcept;

}  // namespace lowering

std::uint64_t lowering::add_to_cell(Cell& cell, std::uint64_t delta) noexcept { return cell.fetch_add_acq_rel(delta); }

std::uint64_t lowering::swap_cell(Cell& cell, std::uint64_t value) noexcept { return cell.exchange_acq_rel(value); }

bool lowering::replace_cell(Cell& cell, std::uint64_t expected, std::uint64_t desired) noexcept {
    return cell.cas_acq_rel(expected, desired).is_ok();
}

lowering::WidePair lowering::load_wide_cell(WideCell const& cell) noexcept { return cell.load_acquire(); }

void lowering::store_wide_cell(WideCell& cell, WidePair value) noexcept { cell.store_release(value); }

bool lowering::replace_wide_cell(WideCell& cell, WidePair expected, WidePair desired) noexcept {
    return cell.cas_acq_rel(expected, desired).is_ok();
}
