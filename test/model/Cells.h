#pragma once

// The atomic cells of one execution: which location of the memory model stands for
// which bytes of the program.

#include "Knowledge.h"
#include "ProgramMemory.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model {

struct AtomicCell final {
    Address address{std::uint64_t{0}};
    LocationIndex location = ::fixy::index<0>();
    // The message that the last futex wake of the cell saw.
    MessageIndex woken_at = ::fixy::index<0>();
    WordSize size = WordSize::eight;
};

// The complexity of each function is linear in the cells.
class AtomicCells final {
public:
    void clear() noexcept { cells_.clear(); }

    // The cell at address, or no value for an address that starts none.
    [[nodiscard]] ::fixy::Option<AtomicCell> find(Address address) const noexcept {
        for (AtomicCell const cell : cells_)
            if (cell.address == address) return ::fixy::some(AtomicCell{cell});
        return ::fixy::none;
    }
    [[nodiscard]] AtomicCell at(LocationIndex location) const noexcept {
        for (AtomicCell const cell : cells_)
            if (cell.location == location) return cell;
        ::fixy::fatal("each location of an execution has a cell");
    }

    // Puts a cell with a location of its own into the table.
    void add(AtomicCell const& cell) noexcept { keep(cells_, cell); }

    void set_woken_at(LocationIndex location, MessageIndex message) noexcept {
        for (std::size_t place = 0; place < cells_.size(); ++place) {
            AtomicCell cell = *cells_.view().get(place).expect("the place of a cell");
            if (cell.location != location) continue;
            cell.woken_at = message;
            cells_.set(LocationIndex::check(place).expect("the place of a cell"), cell);
        }
    }

    // Takes each cell out of the table that holds one of the size bytes at first.
    void forget(Address first, std::size_t size) noexcept {
        ::fixy::FixedList<AtomicCell, kLocations> left{};
        for (AtomicCell const cell : cells_)
            if (!overlaps_(cell, first, size)) keep(left, cell);
        if (left.size() != cells_.size()) cells_ = left;
    }

private:
    [[nodiscard]] static bool overlaps_(AtomicCell const& cell, Address first, std::size_t size) noexcept {
        return cell.address.raw() < first.raw() + size && first.raw() < cell.address.raw() + bytes_of(cell.size);
    }

    ::fixy::FixedList<AtomicCell, kLocations> cells_{};
};

}  // namespace crucible::test::model
