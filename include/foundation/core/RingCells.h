#pragma once

// The plain cells of a ring, and their doors.
//
//   RingCells<T, Capacity>        Capacity plain cells of T
//   cells.store(index, value)      writes the cell of index
//   cells.load(index)              reads the cell of index
//   cells.store_each(first, count, make)
//                                  writes the values of make into count cells from
//                                  first on
//   cells.store_run(first, items)  writes items into the cells from first on,
//                                  and wraps at the end of the cells
//   cells.store_run_to_end(first, items)
//                                  the same for a run that does not wrap
//   cells.load_run(first, out)     reads the cells from first on into out, and
//                                  wraps at the end of the cells
//   cells.lend_run(first, most, body)
//                                  lends the cells from first on to body, in
//                                  place, up to the end of the cells
//   cells.prefetch_run<Count>(first)
//                                  asks the cache for the lines of Count cells
//                                  from first on
//   cells.store_all(items), cells.load_all(out), cells.lend_all(body)
//                                  the same for each cell, with a count that the
//                                  type holds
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
// plain load, the plain store or the copy of the access.
//
// A store or a load of a run of at most two lines copies word by word in line
// (copy_short of foundation/core/MemoryRuns.h).  A call of memcpy costs a push of
// some items more than its stores, and it forces the position of the push out of its
// registers.  A copy whose size the compiler does not know can also become a string
// instruction, and the start of that takes longer than the copy of a line.
//
// A store of one value copies it part by part (foundation/core/FreshCopy.h), because a
// push often stores a value that its caller built a moment before.
//
// A run holds at most Capacity items, because a run of more items would
// write a cell two times.  The run doors end the process for a longer run,
// in each build.
//
// lend_run copies nothing.  The reader of the ring calls it after the acquire
// of the index that published the cells, and it frees the cells only after the
// call.  So no writer stores a cell while the body reads it.  The body keeps no
// borrow of the run after the call (CellRunBody).
//
// The protocol hands each value of a cell from one thread to another, so
// each class states handoff_cell{} of foundation/Transfer.h.  A class that
// states synchronized{} and holds cells in a plain private part then needs a
// value that is Sendable, and no value that two threads can match at the same
// time (the plain state of a synchronized class).

#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Bits.h>
#include <foundation/core/CopyElement.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/FreshCopy.h>
#include <foundation/core/Index.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/OwnLines.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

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

namespace detail {

// A word that the compiler loads by itself, and not in one vector load with the
// word beside it.  A send of a session moves the position of the producer of its ring
// before it pushes, and the send before stored one word of it.  A core forwards no store
// into a wider load, so a move with one load of both words would wait for the
// cache at each send.  In the bench of a session that wait takes 6 ns.  The
// compiler merges no two holder checks of a receive across this word, so the
// position of the consumer does without it (test/shape/check_session_send.py).
[[nodiscard]] CRUCIBLE_INLINE constexpr std::uint64_t take_word_alone(std::uint64_t word) noexcept {
    if !consteval {
        __asm__("" : "+r"(word));
    }
    return word;
}

// The store of one value into a cell of a ring.  The caller of a push can have built the
// value a moment before, so it copies part by part (foundation/core/FreshCopy.h).
template <RingCellValue T>
[[gnu::always_inline]] inline void store_cell_(T* cell, T const& value) noexcept {
    if constexpr (SignalElement<T>) {
        *cell = value;
    } else {
        copy_fresh_value_(cell, value);
    }
}

}  // namespace detail

// The value of a cell that a ring lends in place: a cell value that holds no
// address.  A body can copy each cell that it reads.  A copy of a value that
// hands an address on, such as the word of a Box, would be a second holder of
// the address, so a ring gives such a value only through a pop.
template <class T>
concept RingLendValue = RingCellValue<T> && copy_kind_v<T> != CopyKind::borrow;

// The body of a lent run of cells: it takes the View of the cells, gives void
// and throws nothing.  It holds no linear value, stores no borrow outside the
// call and keeps none for its next call (RepeatGates of
// foundation/core/DoorGates.h), so no code reads a cell through the View after
// the reader of the ring freed it.  A visit can call it for two runs.
template <class Body, class T>
concept CellRunBody =
    ::foundation::linear::LentNothrowCall<Body&, View<T const>>
    && std::is_void_v<::foundation::linear::lent_result_t<Body&, View<T const>>> && RepeatGates<Body, View<T const>>;

// One plain cell of a ring, beside the turn word that orders it.
template <RingCellValue T>
class[[= ::foundation::transfer::handoff_cell{}]] RingCell : ::foundation::Pinned<RingCell<T>> {
    T value_{};

public:
    constexpr RingCell() noexcept = default;

    // Writes the cell.  The protocol of the ring orders the write before the
    // read of a reader.
    void store(T const& value) noexcept { detail::store_cell_(__builtin_addressof(value_), value); }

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

    // True when copy_short and copy_fixed take a run of the cells.  The run of a signal
    // copies no byte.  A value with the tag of a sum has no such run, because the two write
    // through a pointer to bytes (holds_sum_tag_v of foundation/core/CopyElement.h).
    static constexpr bool has_short_run_ = !detail::SignalElement<T> && !detail::holds_sum_tag_v<T>;
    // The most items of a run that a door copies in line: two lines of items.  A
    // value of more than two lines has no such run.
    static constexpr std::size_t short_run_ = !has_short_run_            ? 0
                                            : 128 / sizeof(T) < Capacity ? 128 / sizeof(T)
                                                                         : Capacity;

    // Copies count items, fewer than two times Part, with two copies of the largest power
    // of two that count holds.  The two overlap when count is less than two of them, and
    // each has a constant size.  A batch copies items that lie in memory, so wide copies
    // wait for no store.
    template <std::size_t Part>
    [[gnu::always_inline]] static void copy_few_(T* to, T const* from, std::size_t count) noexcept {
        if (count < Part) {
            if constexpr (Part > 1) copy_few_<Part / 2>(to, from, count);
            return;
        }
        using ::foundation::os::RunRelation;
        ::foundation::os::copy_fixed<Part * sizeof(T), RunRelation::apart>(to, from);
        ::foundation::os::copy_fixed<Part * sizeof(T), RunRelation::apart>(to + (count - Part), from + (count - Part));
    }

    // The count of the cells from first to the end of the cells.
    [[nodiscard]] static constexpr std::size_t room_to_end_(Index<Capacity> first) noexcept {
        return Capacity - first.raw();
    }

    static constexpr std::size_t line_bytes_ = 64;

    // Asks for the lines of one cell, from its first byte on.
    template <std::size_t... Line>
    [[gnu::always_inline]] static void prefetch_lines_(T const& cell, std::index_sequence<Line...> /*lines*/) noexcept {
        (prefetch_byte<PrefetchAccess::read, 3, Line * line_bytes_>(cell), ...);
    }

public:
    // The whole cells of one cache line, and one for a cell that is as long as a line or longer.
    static constexpr std::size_t cells_of_a_line = sizeof(T) < line_bytes_ ? line_bytes_ / sizeof(T) : 1;
    // The most cells that one cache line can touch.  A cell whose size does not divide the line
    // can lie across two lines, so a line can also hold the end of one cell and the start of
    // another one.
    static constexpr std::size_t most_cells_of_a_line = sizeof(T) % line_bytes_ == 0 ? 1
                                                      : line_bytes_ % sizeof(T) == 0 ? cells_of_a_line
                                                                                     : line_bytes_ / sizeof(T) + 2;

    RingCells() noexcept = default;

    // Writes the cell of index.
    void store(Index<Capacity> index, T const& value) noexcept { detail::store_cell_(&cells_[index.raw()], value); }

    // Reads the cell of index.
    [[nodiscard]] T load(Index<Capacity> index) const noexcept { return cells_[index.raw()]; }

    // Writes make(0), make(1) and so on into count cells from first on, which end at
    // the end of the cells or before it.  One test covers the run, so the compiler can
    // put more values into one store.  A loop over store tests each index.
    // Complexity: count calls of make.
    template <class Make>
        requires ::foundation::linear::LentNothrowCallTo<T, Make&, std::size_t> && RepeatGates<Make, std::size_t>
    [[gnu::always_inline]] void store_each(Index<Capacity> first, std::size_t count, Make&& make) noexcept {
        CRUCIBLE_FATAL_INVARIANT(count <= room_to_end_(first));
        repeat_body_t<Make, std::size_t>& value_at = make;
        T* const at = &cells_[first.raw()];
        for (std::size_t position = 0; position < count; ++position)
            detail::store_cell_(at + position, ::foundation::linear::call_lent(value_at, position));
    }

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
        if constexpr (short_run_ != 0) {
            if (tail == 0 && head <= short_run_) {
                ::foundation::os::copy_short<short_run_, ::foundation::os::RunRelation::apart>(&cells_[first.raw()],
                                                                                               source, head);
                return;
            }
        }
        __builtin_memcpy(&cells_[first.raw()], source, head * sizeof(T));
        if (tail > 0) [[unlikely]] {
            __builtin_memcpy(&cells_[0], source + head, tail * sizeof(T));
        }
    }

    // Writes the items into the cells from first on.  The run ends at the end of the cells or
    // before it, so there is no second copy.  The compiler can know the count of a short array of
    // the caller.  In the second copy of store_run it then finds a read past that array, and the
    // build ends with a warning.  Complexity: linear in the items.
    void store_run_to_end(Index<Capacity> first, View<T const> items) noexcept {
        std::size_t const count = items.size();
        CRUCIBLE_FATAL_INVARIANT(count <= room_to_end_(first));
        if constexpr (has_short_run_) {
            T const* const source = first_of_(detail::BaseLayerRead{}, items);
            if constexpr (short_run_ != 0) {
                if (count <= short_run_) {
                    ::foundation::os::copy_short<short_run_, ::foundation::os::RunRelation::apart>(&cells_[first.raw()],
                                                                                                   source, count);
                    return;
                }
            }
            ::foundation::os::copy_run<::foundation::os::RunRelation::apart>(&cells_[first.raw()], source, count);
        } else if constexpr (!detail::SignalElement<T>) {
            // A value with the tag of a sum goes in cell by cell, because copy_run writes bytes.
            T* const at = &cells_[first.raw()];
            std::size_t position = 0;
            for (T const& item : items)
                detail::store_cell_(at + position++, item);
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
        if constexpr (short_run_ != 0) {
            if (tail == 0 && head <= short_run_) {
                ::foundation::os::copy_short<short_run_, ::foundation::os::RunRelation::apart>(
                    target, &cells_[first.raw()], head);
                return;
            }
        }
        __builtin_memcpy(target, &cells_[first.raw()], head * sizeof(T));
        if (tail > 0) [[unlikely]] {
            __builtin_memcpy(target + head, &cells_[0], tail * sizeof(T));
        }
    }

    // Writes the items into the cells from first on, and reads such a run.  The run ends at
    // the end of the cells or before it, and the cells hold at most two lines of items.  So
    // the copy always stands in line, with no wrap and no call.
    //
    // The check ends the path in each contract semantic.  Under the observe semantic the
    // compiler goes on after a CRUCIBLE_PRE, and it then finds a copy past the cells on a
    // path that never runs.  copy_fixed ends the build for such a copy.
    [[gnu::always_inline]] void store_few(Index<Capacity> first, View<T const> items) noexcept
        requires(short_run_ == Capacity)
    {
        CRUCIBLE_FATAL_INVARIANT(items.size() <= room_to_end_(first));
        copy_few_<bit_floor(Capacity)>(&cells_[first.raw()], first_of_(detail::BaseLayerRead{}, items), items.size());
    }
    [[gnu::always_inline]] void load_few(Index<Capacity> first, View<T> out) const noexcept
        requires(short_run_ == Capacity)
    {
        CRUCIBLE_FATAL_INVARIANT(out.size() <= room_to_end_(first));
        copy_few_<bit_floor(Capacity)>(first_of_(detail::BaseLayerRead{}, out), &cells_[first.raw()], out.size());
    }

    // Writes each cell from items.  The type of items holds the count, so the size
    // of the copy is a constant.
    //
    // A count that is no power of two goes in with two copies that overlap (copy_few_).
    // The next reader of the cells is another thread.  It loads them from the cache after
    // both copies are there, so no load waits for the overlap.  A line of seven words
    // then costs two stores, and a copy in pieces costs three.
    [[gnu::always_inline]] void store_all(View<T const, Capacity> items) noexcept
        requires(has_short_run_)
    {
        constexpr std::size_t power = bit_floor(Capacity);
        T const* const from = first_of_(detail::BaseLayerRead{}, items);
        if constexpr (power == Capacity) {
            ::foundation::os::copy_fixed<Capacity * sizeof(T), ::foundation::os::RunRelation::apart>(&cells_[0], from);
        } else {
            copy_few_<power>(&cells_[0], from, Capacity);
        }
    }

    // Reads each cell into out, with a copy of a constant size.  The next reader of out is
    // often this thread, a moment later.  So the pieces of the copy do not overlap, and a
    // load of an item finds its bytes in one store.
    [[gnu::always_inline]] void load_all(View<T, Capacity> out) const noexcept
        requires(has_short_run_)
    {
        ::foundation::os::copy_fixed<Capacity * sizeof(T), ::foundation::os::RunRelation::apart>(
            first_of_(detail::BaseLayerRead{}, out), &cells_[0]);
    }

    // Lends each cell to body, in place.  The optimizer sees the count of the View
    // as a constant.  The caller orders the read, as for load_run.  Complexity: the
    // cost of body.
    template <class Body>
        requires RingLendValue<T> && CellRunBody<Body, T>
    [[gnu::always_inline]] void lend_all(Body&& body) const noexcept {
        ::foundation::linear::call_lent(static_cast<repeat_body_t<Body, View<T const>>&>(body),
                                        View<T const>{detail::view_of_array_<T const, Capacity>(cells_)});
    }

    // Lends the cells from first on to body, in place: at most `most` cells, and
    // no cell past the end of the cells, so the run is contiguous.  It gives the
    // count of the lent cells, and it calls no body for a count of zero.  The
    // caller orders the read, as for load_run.  Complexity: the cost of body.
    template <class Body>
        requires RingLendValue<T> && CellRunBody<Body, T>
    [[nodiscard, gnu::always_inline]] std::size_t lend_run(Index<Capacity> first, std::size_t most,
                                                           Body&& body) const noexcept {
        View<T const> const whole{detail::view_of_array_<T const, Capacity>(cells_)};
        View<T const> const run = whole.suffix_after(first.raw()).prefix_up_to(most);
        if (run.size() == 0) [[unlikely]]
            return 0;
        ::foundation::linear::call_lent(static_cast<repeat_body_t<Body, View<T const>>&>(body), run);
        return run.size();
    }

    // Makes the core of the caller the one holder of the cache lines of the cells from first
    // on (foundation/core/OwnLines.h).  The caller read each of these cells, and it did not
    // give them back.
    [[gnu::always_inline]] void own_from(Index<Capacity> first) noexcept {
        detail::own_elements_(&cells_[first.raw()], room_to_end_(first));
    }

    // The same for at most count cells from first on, and for no cell past the end of the cells.
    [[gnu::always_inline]] void own_run(Index<Capacity> first, std::size_t count) noexcept {
        std::size_t const room = room_to_end_(first);
        detail::own_elements_(&cells_[first.raw()], count < room ? count : room);
    }

    // Asks the cache for the lines of Count cells from first on, and wraps at the end of the
    // cells.  It asks for each line in which a cell of the run starts, and for each later line of
    // a cell that is longer than a line.  The end of the last cell can lie in one line more, and
    // the run after this one starts in that line.
    //
    // It is a hint: it reads no cell and changes no value, so it needs no order of the protocol.
    // But a line that a writer still fills goes to the reader too early.  A line of the run can
    // also touch cells before first and after the run, at most most_cells_of_a_line - 1 on each
    // side.  Complexity: one instruction for each line.
    template <std::size_t Count>
        requires(Count <= Capacity)
    [[gnu::always_inline]] void prefetch_run(Index<Capacity> first) const noexcept {
        if constexpr (!detail::SignalElement<T>) {
            constexpr std::size_t lines_of_a_cell = (sizeof(T) + line_bytes_ - 1) / line_bytes_;
            for (std::size_t cell = 0; cell < Count; cell += cells_of_a_line)
                prefetch_lines_(cells_[(first.raw() + cell) % Capacity], std::make_index_sequence<lines_of_a_cell>{});
        }
    }

    // The same reads into the run of a frame, which a frame door lends.
    template <::foundation::brand::IsBrand Brand, std::size_t Extent>
    void load_run(Index<Capacity> first, ViewMut<T, Brand, Extent> const& out) const noexcept {
        load_run(first, View<T>{detail::run_of_(out)});
    }
    template <::foundation::brand::IsBrand Brand>
        requires(has_short_run_)
    [[gnu::always_inline]] void load_all(ViewMut<T, Brand, Capacity> const& out) const noexcept {
        load_all(detail::run_of_(out));
    }
};

}  // namespace foundation::core
