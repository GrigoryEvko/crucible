// The cold doors of the cells of the slot blocks (foundation/SlotCell.h): the
// take of a run of the map of the offsets, and its release.

#include <foundation/SlotCell.h>

#include <foundation/ThreadSlot.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Report.h>

#include <cstdint>

namespace foundation::detail {

namespace {

// The bits of a run of units at the first unit of a word.
[[nodiscard]] std::uint64_t run_bits(std::uint32_t units) noexcept {
    return units == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << units) - 1;
}

}  // namespace

std::uint32_t SlotCellDoor::take_run(std::uint32_t units, std::uint32_t align_units) noexcept {
    std::uint64_t const run = run_bits(units);
    for (std::uint32_t word = 0; word < kSlotOffsetWords; ++word) {
        core::Atomic<std::uint64_t>& taken = slot_cell_map.taken_units[word];
        std::uint64_t seen = taken.load_acquire();
        std::uint32_t first = 0;
        while (first + units <= 64) {
            std::uint64_t const bits = run << first;
            if ((seen & bits) != 0) {
                first += align_units;
                continue;
            }
            if (taken.cas_acq_rel(seen, seen | bits).is_ok()) {
                return (word * 64 + first) * static_cast<std::uint32_t>(kSlotUnitBytes);
            }
            // Another mint or release changed the word: read it again from
            // its first unit.
            seen = taken.load_acquire();
            first = 0;
        }
    }
    core::fatal(
        "the blocks of the thread slots have no free run of {} bytes at an alignment of {} bytes: offsets hold the "
        "{} bytes of each block.  Release the offsets of objects that ended (release_slot_offset), or raise "
        "kSlotBlockBytes.",
        units * kSlotUnitBytes, align_units * kSlotUnitBytes, kSlotBlockBytes);
}

void SlotCellDoor::give_run(std::uint32_t byte_offset, std::uint32_t units) noexcept {
    std::uint32_t const bytes = units * static_cast<std::uint32_t>(kSlotUnitBytes);
    std::uint32_t const high_water = thread_slot_table.high_water.load_acquire();
    // A byte that holds zero keeps its page untouched: the read of a page that
    // no thread wrote maps the zero page, and the first write stays with the
    // owner of the slot.
    for (std::uint32_t slot = 0; slot < high_water; ++slot) {
        unsigned char* const cell = &thread_slot_blocks[slot].bytes[byte_offset];
        for (std::uint32_t at = 0; at < bytes; ++at) {
            if (cell[at] != 0) cell[at] = 0;
        }
    }
    std::uint32_t const unit = byte_offset / static_cast<std::uint32_t>(kSlotUnitBytes);
    static_cast<void>(slot_cell_map.taken_units[unit / 64].fetch_and_acq_rel(~(run_bits(units) << (unit % 64))));
}

}  // namespace foundation::detail
