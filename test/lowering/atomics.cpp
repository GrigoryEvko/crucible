// The lowering probe of the atomic cell of the base: an add, an exchange and
// a compare-and-swap of a word of 64 bits (foundation/core/Atomic.h).  On
// aarch64 with no LSE instruction, each operation calls an outline atomic of
// the support library (test/lowering/check_lowering.py).

#include <foundation/core/Atomic.h>

#include <cstdint>

namespace lowering {

using Cell = ::foundation::core::Atomic<std::uint64_t>;

std::uint64_t add_to_cell(Cell& cell, std::uint64_t delta) noexcept;
std::uint64_t swap_cell(Cell& cell, std::uint64_t value) noexcept;
bool replace_cell(Cell& cell, std::uint64_t expected, std::uint64_t desired) noexcept;

}  // namespace lowering

std::uint64_t lowering::add_to_cell(Cell& cell, std::uint64_t delta) noexcept { return cell.fetch_add_acq_rel(delta); }

std::uint64_t lowering::swap_cell(Cell& cell, std::uint64_t value) noexcept { return cell.exchange_acq_rel(value); }

bool lowering::replace_cell(Cell& cell, std::uint64_t expected, std::uint64_t desired) noexcept {
    return cell.cas_acq_rel(expected, desired).is_ok();
}
