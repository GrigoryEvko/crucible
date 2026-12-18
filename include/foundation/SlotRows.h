#pragma once

// Rows of words, one row for each thread slot (foundation/ThreadSlot.h), in
// one reservation of address space: the shards of a sharded structure whose
// shard of a thread is larger than a slot cell (foundation/SlotCell.h), such
// as the histogram of each recording thread.
//
//   mint_slot_rows<T, N>()          reserves kMaxThreadSlots rows of N words
//                                   of T.  Cold
//   rows.load_own(index)            a word of the row of the calling thread
//   rows.store_own(index, value)    stores a word of that row
//   rows.warm_own_row()             writes each page of that row one time,
//                                   off the hot path
//   rows.for_each_word(nondet, body)
//                                   gives body each word of each row that a
//                                   thread ever held, in the order of the
//                                   slots and of the words
//
// Reservation
//   The mint maps the rows for reads and writes with no reserve of swap
//   (reserve_read_write of foundation/os/PageSource.h, MAP_NORESERVE).  No
//   page has a frame until a thread writes it, and each word reads zero
//   until then.  So the rows cost address space, and only the pages that
//   threads write cost memory.  Under vm.overcommit_memory=2 the kernel
//   ignores MAP_NORESERVE and charges the whole reservation, so the mint
//   gives a Result: a refused reserve is an error of the caller, not an end
//   of the process.  A row is a whole count of 4 KiB, so no two rows share a
//   page of 4 KiB.  The reservation is the one owner of the rows, and the
//   end of the object unmaps it.
//
// Words
//   The calling thread is the one writer of its row: load_own is a relaxed
//   load, and store_own a release store.  A reader loads each word with
//   acquire order.  While threads write, the value of a read depends on the
//   schedule, so for_each_word takes the right to read nondeterminism.  T is
//   std::uint32_t or std::uint64_t.
//
// Pages
//   The first write of a page is by the thread of its row, so the page lands
//   on the NUMA node of that thread.  That first write takes a page fault.
//   warm_own_row writes each page of the row of the calling thread one time,
//   so a thread that calls it where it starts takes no fault on its hot path.
//   A thread that reuses a slot keeps the words and the pages of the thread
//   before it.  The words are right for a sum, because the next owner adds to
//   the value of the last one.  But the pages stay on the node of the thread
//   that first wrote them.

#include <foundation/Linear.h>
#include <foundation/Lifetime.h>
#include <foundation/Platform.h>
#include <foundation/ThreadSlot.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/AtomicWord.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation {

// The type of a word of a row: an unsigned word of 32 or 64 bits.
template <class T>
concept SlotRowWord = std::same_as<T, std::uint32_t> || std::same_as<T, std::uint64_t>;

// The bytes of a row are a whole count of this size, the page of x86-64.
inline constexpr std::size_t kSlotRowAlignBytes = 4096;

// The largest row: 1 MiB, so a reservation holds at most 1 GiB.
inline constexpr std::size_t kMaxSlotRowBytes = std::size_t{1} << 20;

// A shape of the rows of mint_slot_rows: a word of a row, and from 1 word to
// the words of the largest row.
template <class T, std::size_t N>
concept SlotRowsShape = SlotRowWord<T> && (N > 0) && (N <= kMaxSlotRowBytes / sizeof(T));

template <class T, std::size_t N>
    requires SlotRowsShape<T, N>
class SlotRows;

template <class T, std::size_t N>
    requires SlotRowsShape<T, N>
[[nodiscard]] core::Result<SlotRows<T, N>, os::Errno> mint_slot_rows() noexcept;

// The key of the constructor of SlotRows.  Only mint_slot_rows builds one, so
// each object of SlotRows holds the rows of a reserve of the mint.
class SlotRowsKey {
    template <class T, std::size_t N>
        requires SlotRowsShape<T, N>
    friend auto mint_slot_rows() noexcept -> core::Result<SlotRows<T, N>, os::Errno>;

    constexpr SlotRowsKey() noexcept {}

public:
    constexpr SlotRowsKey(SlotRowsKey const&) noexcept {}
};

// The rows of N words of T, one for each thread slot (the reservation).  Many
// threads use one object at the same time (synchronized): each one writes
// only the words of its own row, and no member of the object, so each door
// is const.  The private parts are the reservation, its committed range, the
// bytes of a row and the first byte, which the mint gives and the object
// never changes.
template <class T, std::size_t N>
    requires SlotRowsShape<T, N>
class[[= ::foundation::transfer::synchronized{}]] SlotRows {
public:
    // The bytes of one row: the words, rounded up to a whole count of
    // kSlotRowAlignBytes.
    static constexpr std::size_t row_bytes =
        (N * sizeof(T) + kSlotRowAlignBytes - 1) / kSlotRowAlignBytes * kSlotRowAlignBytes;

    SlotRows(SlotRows&& other) noexcept = default;
    SlotRows(SlotRows const&) = delete("the rows have one owner, which unmaps them at its end");
    SlotRows& operator=(SlotRows const&) = delete("the rows have one owner, which unmaps them at its end");
    SlotRows& operator=(SlotRows&&) = delete("the rows own one reservation for their life and take no other");
    ~SlotRows() = default;

    // A word of the row of the calling thread, with relaxed order: the thread
    // is the one writer of its row.  The first use of a thread claims its slot.
    [[nodiscard]] CRUCIBLE_INLINE T load_own(core::Index<N> index) const noexcept {
        return core::detail::load_word<core::detail::WordOrder::relaxed>(own_words_()[index.raw()]);
    }

    // Stores a word of the row of the calling thread, with release order, so
    // a reader that loads it with acquire order sees each earlier store of
    // the row.
    CRUCIBLE_INLINE void store_own(core::Index<N> index, T value) const noexcept {
        core::detail::store_word<core::detail::WordOrder::release>(own_words_()[index.raw()], value);
    }

    // Writes the first word of each page of the row of the calling thread
    // with the value that it holds (the pages).  Complexity: one store for
    // each page of a row, and one page fault for each page that no thread
    // wrote.
    void warm_own_row() const noexcept {
        T* const words = own_words_();
        for (std::size_t at = 0; at < N; at += kSlotRowAlignBytes / sizeof(T)) {
            core::detail::store_word<core::detail::WordOrder::relaxed>(
                words[at], core::detail::load_word<core::detail::WordOrder::relaxed>(words[at]));
        }
    }

    // Calls body with the index and the value of each word of each row up to
    // the high water of the slots (thread_slot_high_water), in the order of
    // the slots and then of the words.  Each value is an acquire load.
    // Complexity: N times the slots that a thread ever held.
    template <class Body>
    void for_each_word(::foundation::effects::cap::Nondet /*nondet*/, Body&& body) const noexcept {
        std::uint32_t const high_water = thread_slot_high_water();
        for (std::uint32_t slot = 0; slot < high_water; ++slot) {
            T const* const words = row_words_(slot);
            for (core::Index<N> const index : core::IndexRange<N>{}) {
                ::foundation::linear::call_lent(
                    body, index, core::detail::load_word<core::detail::WordOrder::acquire>(words[index.raw()]));
            }
        }
    }

    // The rows of a reservation of mint_slot_rows, which alone builds the key.
    SlotRows(SlotRowsKey /*key*/, os::Reservation&& reservation, os::CommittedRange committed) noexcept
        : reservation_{static_cast<os::Reservation&&>(reservation)},
          committed_{committed},
          first_{first_of_(core::detail::BaseLayerRead{}, reservation_.bytes_of(committed_))} {}

private:
    // The words of the row of the slot, whose lifetime starts over its bytes
    // at each call.  The reservation starts at a page, and a row is a whole
    // count of pages, so the row is aligned for T.
    [[nodiscard]] CRUCIBLE_INLINE T* row_words_(std::uint32_t slot) const noexcept {
        void* const row = __builtin_assume_aligned(first_ + std::size_t{slot} * row_bytes, kSlotRowAlignBytes);
        [[assume(row != nullptr)]];
        return ::foundation::lifetime::start_as_array<T>(static_cast<std::uint8_t*>(row), N);
    }

    [[nodiscard]] CRUCIBLE_INLINE T* own_words_() const noexcept { return row_words_(current_thread_slot().raw()); }

    os::Reservation reservation_;
    os::CommittedRange committed_;
    std::uint8_t* first_ = nullptr;
};

// Reserves and commits the rows (the reservation).  The error is the error of
// the reserve or of the commit, such as enomem under
// vm.overcommit_memory=2.  Complexity: two calls of the kernel, and no fault.
template <class T, std::size_t N>
    requires SlotRowsShape<T, N>
[[nodiscard]] core::Result<SlotRows<T, N>, os::Errno> mint_slot_rows() noexcept {
    CRUCIBLE_TRY(reservation,
                 os::reserve_read_write(core::ByteCount{std::size_t{kMaxThreadSlots} * SlotRows<T, N>::row_bytes},
                                        os::ReserveAlignment::page));
    CRUCIBLE_TRY(committed, reservation.commit(reservation.whole()));
    return SlotRows<T, N>{SlotRowsKey{}, static_cast<os::Reservation&&>(reservation), committed};
}

}  // namespace foundation
