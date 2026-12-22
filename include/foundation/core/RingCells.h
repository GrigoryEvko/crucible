#pragma once

// The plain cells of a ring, and their doors.
//
//   RingCells<T, Capacity>        Capacity plain cells of T
//   cells.store(index, value)      writes the cell of index
//   cells.load(index)              reads the cell of index
//   cells.store_run(first, items)  writes items into the cells from first on,
//                                  and wraps at the end of the cells
//   cells.load_run(first, out)     reads the cells from first on into out, and
//                                  wraps at the end of the cells
//   RingCell<T>                    one plain cell: store(value) and load()
//
// A cell of a ring is plain.  The protocol of the ring orders each access
// through a cell of the Atomic family (foundation/core/Atomic.h): a writer
// stores a cell and then publishes an index or a turn word with release
// order, and a reader acquires that index or turn word before it reads the
// cell.  So two accesses of one cell never race, and the cell needs no atomic
// step.  Each access is one door of this header, so a model check of the
// family can record each access of a cell and report two accesses that no
// edge of the protocol orders.  In each build of the product a door is the
// plain load, the plain store or the memcpy of the access.
//
// A run holds at most Capacity items, because a run of more items would
// write a cell two times.  The run doors end the process for a longer run,
// in each build.
//
// The protocol hands each value of a cell from one thread to another, so
// each class states handoff_cell{} of foundation/Transfer.h.  A class that
// states synchronized{} and holds cells in a plain private part then needs a
// value that is Sendable, and no value that two threads can match at the same
// time (the plain state of a synchronized class).

#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/CopyElement.h>
#include <foundation/core/Index.h>
#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>

#include <cstddef>
#include <type_traits>

namespace foundation::core {

namespace detail {

// The test of a cell value, from its kind and from the fact that it is a
// signal.  It is one expression, so the refusal of a ring names the kind.
[[nodiscard]] consteval bool is_cell_kind_(CopyKind kind, bool is_signal) {
    return is_signal || is_byte_copy_or_borrow_(kind);
}
template <CopyKind Kind, bool IsSignal>
concept IsCellKind = is_cell_kind_(Kind, IsSignal);

}  // namespace detail

// The value of a plain cell of a ring: an element that the ring copies as
// bytes (detail::ByteCopyElement of foundation/core/CopyElement.h).  The value
// can hold an address, such as the word of a Box, because a ring hands each
// value on: the push that stores a cell gives the value up, and one pop takes
// it.  So the copy in the cell is the one holder between the two, and the ring
// makes no second holder of the address.  The value can also be a signal, an
// empty class that carries no byte (detail::SignalElement): the ring moves its
// index and copies no byte of the signal.
template <class T>
concept RingCellValue = detail::IsCellKind<copy_kind_v<T>, detail::SignalElement<T>> && !std::is_array_v<T>;

// One plain cell of a ring, beside the turn word that orders it.
template <RingCellValue T>
class[[= ::foundation::transfer::handoff_cell{}]] RingCell : ::foundation::Pinned<RingCell<T>> {
    T value_{};

public:
    constexpr RingCell() noexcept = default;

    // Writes the cell.  The protocol of the ring orders the write before the
    // read of a reader.
    void store(T const& value) noexcept { value_ = value; }

    // Reads the cell.
    [[nodiscard]] T load() const noexcept { return value_; }
};

// The plain cells of a ring.
template <RingCellValue T, std::size_t Capacity>
    requires IndexCount<Capacity>
class[[= ::foundation::transfer::handoff_cell{}]] RingCells : ::foundation::Pinned<RingCells<T, Capacity>> {
    T cells_[Capacity]{};

    static_assert(PaddedListFits<T, Capacity>,
                  "RingCells<T, Capacity> holds a list of more than padded_list_limit (63) elements with a padding "
                  "bit.  GCC clears each padding hole with a store of its own.  Make each padding byte a named member "
                  "of the element");

    // The count of the cells from first to the end of the cells.
    [[nodiscard]] static constexpr std::size_t room_to_end_(Index<Capacity> first) noexcept {
        return Capacity - first.raw();
    }

public:
    RingCells() noexcept = default;

    // Writes the cell of index.
    void store(Index<Capacity> index, T const& value) noexcept { cells_[index.raw()] = value; }

    // Reads the cell of index.
    [[nodiscard]] T load(Index<Capacity> index) const noexcept { return cells_[index.raw()]; }

    // Writes the items into the cells from first on, and wraps at the end of
    // the cells.  Two copies at most.  Complexity: linear in the items.
    void store_run(Index<Capacity> first, View<T const> items) noexcept {
        std::size_t const count = items.size();
        CRUCIBLE_PRE(count <= Capacity);
        if constexpr (detail::SignalElement<T>) return;
        std::size_t const room = room_to_end_(first);
        std::size_t const head = room < count ? room : count;
        std::size_t const tail = count - head;
        T const* const source = first_of_(detail::BaseLayerRead{}, items);
        __builtin_memcpy(&cells_[first.raw()], source, head * sizeof(T));
        if (tail > 0) [[unlikely]] {
            __builtin_memcpy(&cells_[0], source + head, tail * sizeof(T));
        }
    }

    // Reads the cells from first on into out, and wraps at the end of the
    // cells.  Two copies at most.  Complexity: linear in the items of out.
    void load_run(Index<Capacity> first, View<T> out) const noexcept {
        std::size_t const count = out.size();
        CRUCIBLE_PRE(count <= Capacity);
        if constexpr (detail::SignalElement<T>) return;
        std::size_t const room = room_to_end_(first);
        std::size_t const head = room < count ? room : count;
        std::size_t const tail = count - head;
        T* const target = first_of_(detail::BaseLayerRead{}, out);
        __builtin_memcpy(target, &cells_[first.raw()], head * sizeof(T));
        if (tail > 0) [[unlikely]] {
            __builtin_memcpy(target + head, &cells_[0], tail * sizeof(T));
        }
    }

    // The same read into the run of a frame, which a frame door lends.
    template <::foundation::brand::IsBrand Brand, std::size_t Extent>
    void load_run(Index<Capacity> first, ViewMut<T, Brand, Extent> const& out) const noexcept {
        load_run(first, View<T>{detail::run_of_(out)});
    }
};

}  // namespace foundation::core
