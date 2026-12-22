#pragma once

// A table of records of one type in one section of a reservation, with a
// commit in steps from the first byte of the section (the record table).
// foundation/alloc/Records.h holds its tokens and its view.
//
//   RecordPlace                   the place of a table in its reservation: the
//                                 offset of its first record, the count of
//                                 records and the step of a commit.  The stride
//                                 is the one of the tag (record_stride_v of
//                                 foundation/alloc/Records.h)
//   RecordTable<T, Tag>           the table of one place of one reservation
//   table.commit_through(index)   commits the section up to the end of the
//                                 record and of its tail, or gives the
//                                 refusal of the kernel
//   table.build(index)            builds T{} at the place of a committed
//                                 record, and gives its Built
//   table.view()                  the RecordView of the table, which reads a
//                                 record of a Built
//   table.at(built)               the same read, as a Ref that borrows the
//                                 table, for an owner that keeps the address
//                                 of a record
//
// Records
//   An allocator keeps its records in large ranges of address space, and a
//   page commits only when a claim asks for a record in it: the heap table, the chunk
//   and slab records of a window, and the registry of the spans.  Each such
//   record is built at its place with a placement new, and read through the
//   address of its place.  The table holds the one placement new, and its view
//   holds the one read, of each table of the allocator, so no owner casts an
//   address.  A record lives at its place for the life of the table, and no
//   door ends it: the owner of the table ends the reservation.
//
// Commit
//   The table commits its section from the front that it read up to the end
//   of the step that holds the record, and then raises the front with
//   fetch_max.  Each step is one mprotect of a range next to the last commit,
//   so the count of mappings grows with the steps of a section and not with
//   its records.  Two threads can commit one step at the same time: the
//   kernel gives it the same access two times.  The front rises only after
//   the commit, with release, so a byte below a front that a thread reads is
//   committed.
//
// Order of a claim
//   Only a commit can be refused, and a build cannot.  So an owner first
//   commits the record of the next index, then claims that index, and then
//   builds the record.  A refused commit then takes no index, and the next
//   claim asks for the same record again.  An owner that claimed first would
//   lose one record of the table at each refusal.
//
// Threads
//   Many threads build the records of one table at the same time, each at an
//   index that it claimed: the claim of a heap, of a chunk or of a record of
//   the span registry.  One thread builds one record, and the owner of the
//   table publishes the record before another thread reads it.  The front is
//   the one word that two threads write.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Records.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Side.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <new>

namespace foundation::alloc {

// The place of a table in its reservation (the records).  The offset is a
// whole count of the alignment of the record, and the step is a whole count
// of pages.
struct RecordPlace final {
    ::foundation::core::ByteCount offset{std::size_t{0}};
    ::foundation::core::ElementCount count{std::size_t{0}};
    ::foundation::core::ByteCount step{std::size_t{0}};
};

// The table of the records of one place of one reservation (the records).
// The owner of the reservation holds the table beside it, and neither moves.
// Each field is const after the construction but the front, which is atomic,
// and each door is const, so the threads that build records share one table
// through a reference to const (the threads).
// shareable{}: a door reads the reservation only for its page size and its
// first byte, and asks it to commit a range of the own section of the table,
// which two threads can ask at the same time (the commit).
template <class T, class Tag>
class[[= ::foundation::transfer::shareable{}]] RecordTable final : private detail::RecordMint {
public:
    // The table of the place in the reservation.  The place lies in the
    // reservation, the stride of the tag holds a record at the alignment of
    // the record, and the step is a whole count of pages.
    RecordTable(::foundation::os::Reservation& reservation, RecordPlace place) noexcept
        : reservation_{&reservation},
          offset_{place.offset.raw()},
          count_{place.count.raw()},
          step_{place.step.raw()},
          first_{reservation.address_of(reservation.whole()) + place.offset.raw()},
          view_{mint_view_<T, Tag>(first_)} {
        CRUCIBLE_FATAL_INVARIANT(stride_ >= sizeof(T) && stride_ % alignof(T) == 0);
        CRUCIBLE_FATAL_INVARIANT(offset_ % alignof(T) == 0);
        CRUCIBLE_FATAL_INVARIANT(step_ != 0 && step_ % reservation.page_size().raw() == 0);
        CRUCIBLE_FATAL_INVARIANT(count_ <= std::size_t{0xFFFFFFFE});
        CRUCIBLE_FATAL_INVARIANT(offset_ <= reservation.size().raw());
        CRUCIBLE_FATAL_INVARIANT(count_ <= (reservation.size().raw() - offset_) / stride_);
    }

    RecordTable(RecordTable const&) = delete("a table holds the one front of the commits of its section");
    RecordTable& operator=(RecordTable const&) = delete("a table holds one section for its life");
    RecordTable(RecordTable&&) = delete("a table holds an atomic front, which other threads reach at its address");
    RecordTable& operator=(RecordTable&&) = delete("a table holds one section for its life");
    ~RecordTable() = default;

    // The count of the records of the place.
    [[nodiscard]] ::foundation::core::ElementCount count() const noexcept {
        return ::foundation::core::ElementCount{count_};
    }

    // The committed bytes of the section, from its first byte.  One acquire
    // load.
    [[nodiscard]] ::foundation::core::ByteCount committed_bytes() const noexcept {
        return ::foundation::core::ByteCount{front_.load_acquire()};
    }

    // The view of the table, which reads the record of a Built (the view of
    // foundation/alloc/Records.h): a copy of one word, which an owner keeps
    // for its fast paths.
    [[nodiscard]] RecordView<T, Tag> view() const noexcept { return view_; }

    // The record of a Built, as the read of the view of the table: a Ref
    // that borrows the table, which keeps the record for its life.  An owner
    // that keeps the address of a record past the call, such as the cell of
    // a thread that names its heap, reads it here.  The pack refuses each
    // explicit template argument.  Complexity: O(1), one multiply and one
    // add.
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    [[nodiscard]] ::foundation::core::Ref<T, ::foundation::brand::undeducible_brand_t<Fresh>>
    at(Built<T, Tag> built) const noexcept {
        return lend_record_<::foundation::brand::undeducible_brand_t<Fresh>>(view_, built);
    }

    // Commits the section up to the end of the stride of the record at the
    // index, and builds nothing.  The table gives no committed byte back, so
    // each record up to the index can then be built with no refusal.  An
    // owner commits the record of an index before it claims the index (the
    // order of a claim).  The index is below the count.  The door writes the
    // front, and no other field of the table, so it is const and many threads
    // call it on one table.  The error is the refusal of the commit, such as
    // enomem under strict overcommit.  Complexity: one acquire load for a
    // committed record, else one mprotect.
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    commit_through(RecordIndex index) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(index.raw() < count_);
        return grow_(end_of_(index));
    }

    // Builds T{} at the place of the record at the index, and gives its Built
    // (the records).  The bytes after the record in its stride are the tail
    // of the record (RecordView::tail_of), committed with it.  The owner then
    // writes the fields of the record through the view.  The index is below
    // the count, and the caller claimed it, so no other thread builds or
    // reads the record during the call.  A commit_through of the index or of
    // a later one came before, or the process ends.  Many threads call the
    // door on one table.  Complexity: one acquire load and the construction
    // of T.
    [[nodiscard]] Built<T, Tag> build(RecordIndex index) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(index.raw() < count_);
        CRUCIBLE_FATAL_INVARIANT(end_of_(index) <= front_.load_acquire());
        std::uint64_t const place = first_ + std::uint64_t{index.raw()} * stride_;
        static_cast<void>(::new(__builtin_bit_cast(void*, place)) T{});
        return mint_built_<T, Tag>(index.raw());
    }

private:
    // The bytes from the first byte of the section to the end of the stride
    // of the record at the index.
    [[nodiscard]] static constexpr std::size_t end_of_(RecordIndex index) noexcept {
        return std::size_t{index.raw()} * stride_ + stride_;
    }

    // Commits the section from the front up to the end of the step that holds
    // end, a count of bytes from the first byte of the section (the commit).
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    grow_(std::size_t end) const noexcept {
        std::size_t const seen = front_.load_acquire();
        if (end <= seen) return ::foundation::core::Unit{};
        // The end of the step, and no byte past the last page of the section.
        std::size_t const page = reservation_->page_size().raw();
        std::size_t const section_end = (count_ * stride_ + (page - 1)) / page * page;
        std::size_t const step_end = (end + (step_ - 1)) / step_ * step_;
        std::size_t const commit_end = step_end < section_end ? step_end : section_end;
        ::foundation::os::ReservedRange const range =
            reservation_
                ->range(::foundation::core::side_as<::foundation::os::side::RangeStart>(
                            ::foundation::core::ByteCount{offset_ + seen}),
                        ::foundation::core::ByteCount{commit_end - seen})
                .expect("the steps of a table lie inside its reservation");
        CRUCIBLE_TRY(committed, reservation_->commit(range));
        static_cast<void>(committed);
        static_cast<void>(front_.fetch_max_acq_rel(commit_end));
        return ::foundation::core::Unit{};
    }

    // The bytes from one record to the next: the stride of the tag.
    static constexpr std::size_t stride_ = RecordView<T, Tag>::kStride;

    ::foundation::os::Reservation* const reservation_;
    std::size_t const offset_;
    std::size_t const count_;
    std::size_t const step_;
    std::uint64_t const first_;
    RecordView<T, Tag> const view_;
    // The committed bytes of the section, from its first byte.  Each thread
    // that commits a record can raise it, so it is atomic and mutable.
    alignas(64) mutable ::foundation::core::Atomic<std::size_t> front_{0};
};

}  // namespace foundation::alloc
