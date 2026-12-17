#pragma once

// A table of records of one type in one section of a reservation, with a
// commit in steps from the first byte of the section (the record table).
//
//   RecordIndex                   the index of a record in its table
//   RecordPlace                   the place of a table in its reservation: the
//                                 offset of its first record, the stride of a
//                                 record, the count of records and the step of
//                                 a commit
//   RecordTable<T, Tag>           the table of one place of one reservation
//   table.build(index)            commits the step of the record, builds T{}
//                                 at its place, and gives its Built
//   table.at(built)               a Ref of the fresh brand of the call to a
//                                 built record
//   Built<T, Tag>                 the index of a record that the table built:
//                                 only build gives one
//   RecordLink<T, Tag>            a Built or none in one word of 32 bits, for a
//                                 record that links another record
//   TaggedLink<T, Tag>            a link and a tag of 32 bits in one word of 64
//                                 bits: the head of a lock-free stack
//
// Atomic links
//   An Atomic holds a RecordLink by its own bits.  A TaggedLink states the
//   word protocol of foundation/core/Atomic.h: the cell alone holds the key
//   that turns a word back into a head, and each word of a cell came from a
//   head, so a link that a cell gives names a built record.
//
// Records
//   An allocator keeps its records in large ranges of address space, and a
//   page commits only when a record in it is built: the heap table, the chunk
//   and slab records of a window, and the registry of the spans.  Each such
//   record is built at its place with a placement new, and read through the
//   address of its place.  The table holds the one placement new and the one
//   read of each table of the allocator, so no owner casts an address.  A
//   record lives at its place for the life of the table, and no door ends it:
//   the owner of the table ends the reservation.
//
// Built
//   build gives the Built of the record that it built, and at() takes only a
//   Built of its own table, so no read reaches a record that no build built
//   (neg_record_table_built_from_number, neg_record_table_read_by_index).  A
//   Built is a number with a private constructor, so a record of a table can
//   hold the Built of another record, and the Tag keeps a Built of one table
//   out of another table.  A Built has trivial copy constructors, so it
//   passes in a register, and a byte_seal of foundation/ByteSeal.h keeps
//   std::bit_cast from building one out of bytes.  A RecordLink holds a Built
//   or none in 32 bits, the index plus one, so a record of zero bytes holds
//   none.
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
// Threads
//   Many threads build the records of one table at the same time, each at an
//   index that it claimed: the claim of a heap, of a chunk or of a record of
//   the span registry.  One thread builds one record, and the owner of the
//   table publishes the record before another thread reads it.  The front is
//   the one word that two threads write.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Id.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Side.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>

namespace foundation::alloc {

template <class T, class Tag>
class RecordTable;

}  // namespace foundation::alloc

namespace foundation::core {

// The door of a record table to the door of a Ref (the doors of the owners
// above foundation/core/Ref.h).  Its one member is private, and each record
// table is its friend.  The invariant: a table lends only a record that its
// build built at the place of a Built, the record lives as long as the table,
// and the brand is the fresh brand of the call.  A home owner row of
// utils/rule-table.txt keeps this definition in this header.
class RecordTableRefDoor final : ::foundation::NoObject<RecordTableRefDoor> {
    template <class T, class Tag>
    friend class ::foundation::alloc::RecordTable;

    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

}  // namespace foundation::core

namespace foundation::alloc {

// The index of a record in its table.
struct RecordIndexTag final {};
using RecordIndex = ::foundation::core::Id<RecordIndexTag, std::uint32_t>;

// The place of a table in its reservation (the records).  The offset and the
// stride are whole counts of the alignment of the record, and the step is a
// whole count of pages.
struct RecordPlace final {
    ::foundation::core::ByteCount offset{std::size_t{0}};
    ::foundation::core::ByteCount stride{std::size_t{0}};
    ::foundation::core::ElementCount count{std::size_t{0}};
    ::foundation::core::ByteCount step{std::size_t{0}};
};

template <class T, class Tag>
class RecordLink;

template <class T, class Tag>
class TaggedLink;

// The index of a record that its table built (Built).  Only the build of the
// table gives one, and a RecordLink gives back the Built that it holds.
template <class T, class Tag>
class Built final {
public:
    [[nodiscard]] constexpr RecordIndex index() const noexcept { return RecordIndex{index_}; }

    [[nodiscard]] friend constexpr bool operator==(Built left, Built right) noexcept {
        return left.index_ == right.index_;
    }

    // The order of the indexes, which is the order of the places.
    [[nodiscard]] friend constexpr bool operator<(Built left, Built right) noexcept {
        return left.index_ < right.index_;
    }

private:
    friend class RecordTable<T, Tag>;
    friend class RecordLink<T, Tag>;

    constexpr explicit Built(std::uint32_t index) noexcept : index_{index} {}

    std::uint32_t index_ = 0;
    // The assignments are user-provided, so std::bit_cast builds no Built from
    // bytes (foundation/ByteSeal.h), and a copy stays trivial.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A Built or none in one word of 32 bits: the index plus one, or zero for
// none (Built).  A record of zero bytes holds none.  Only a Built or the
// empty link makes one, so its word is the word of a built record.  A link is
// trivially copyable, so the state of an owner on OwnerCore holds one, and an
// Atomic holds one by its own bits.  A std::bit_cast of a number to a link is
// a deliberate route, which the rule proof-routes reads at its site.
template <class T, class Tag>
class RecordLink final {
public:
    // The link to no record.
    constexpr RecordLink() noexcept = default;

    // The link to a built record.
    constexpr explicit RecordLink(Built<T, Tag> built) noexcept : word_{built.index_ + 1} {}

    [[nodiscard]] constexpr bool is_none() const noexcept { return word_ == 0; }

    // The Built of the link, or none.
    [[nodiscard]] constexpr ::foundation::core::Option<Built<T, Tag>> built() const noexcept {
        if (word_ == 0) return ::foundation::core::none;
        return ::foundation::core::Option<Built<T, Tag>>::some(Built<T, Tag>{word_ - 1});
    }

    [[nodiscard]] friend constexpr bool operator==(RecordLink left, RecordLink right) noexcept {
        return left.word_ == right.word_;
    }

    // The order of the places, with none first.
    [[nodiscard]] friend constexpr bool operator<(RecordLink left, RecordLink right) noexcept {
        return left.word_ < right.word_;
    }

private:
    template <class, class>
    friend class TaggedLink;

    constexpr explicit RecordLink(std::uint32_t word) noexcept : word_{word} {}

    std::uint32_t word_ = 0;
};

// The head of a lock-free stack of records: a link and a tag of 32 bits,
// which each move of the head raises (the atomic links).  An Atomic holds it
// in one word of 64 bits, so one compare-and-swap moves the link and the tag
// together.  A pop that read a head before a pop and a push of the same
// record finds the tag changed.
template <class T, class Tag>
class TaggedLink final {
public:
    // The head of an empty stack, with the tag zero.
    constexpr TaggedLink() noexcept = default;

    [[nodiscard]] constexpr RecordLink<T, Tag> link() const noexcept { return RecordLink<T, Tag>{word_}; }
    [[nodiscard]] constexpr std::uint32_t tag() const noexcept { return tag_; }

    // The head after one move: the link, and the tag plus one.
    [[nodiscard]] constexpr TaggedLink moved_to(RecordLink<T, Tag> link) const noexcept {
        return TaggedLink{tag_ + 1, link.word_};
    }

    [[nodiscard]] friend constexpr bool operator==(TaggedLink left, TaggedLink right) noexcept {
        return left.tag_ == right.tag_ && left.word_ == right.word_;
    }

    // The word protocol of foundation/core/Atomic.h: the tag in the high 32
    // bits and the word of the link in the low 32 bits.
    using atomic_word_type = std::uint64_t;
    [[nodiscard]] constexpr std::uint64_t to_atomic_word() const noexcept {
        return (std::uint64_t{tag_} << 32) | word_;
    }
    [[nodiscard]] static constexpr TaggedLink
    from_atomic_word(::foundation::core::atomic_word_key<TaggedLink> const& /*key*/, std::uint64_t word) noexcept {
        return TaggedLink{::foundation::core::wrapping_narrow<std::uint32_t>(word >> 32),
                          ::foundation::core::wrapping_narrow<std::uint32_t>(word)};
    }

private:
    constexpr TaggedLink(std::uint32_t tag, std::uint32_t word) noexcept : tag_{tag}, word_{word} {}

    std::uint32_t tag_ = 0;
    std::uint32_t word_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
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
class[[= ::foundation::transfer::shareable{}]] RecordTable final {
public:
    // The table of the place in the reservation.  The place lies in the
    // reservation, its stride holds a record at the alignment of the record,
    // and its step is a whole count of pages.
    RecordTable(::foundation::os::Reservation& reservation, RecordPlace place) noexcept
        : reservation_{&reservation},
          offset_{place.offset.raw()},
          stride_{place.stride.raw()},
          count_{place.count.raw()},
          step_{place.step.raw()},
          first_{reservation.address_of(reservation.whole()) + place.offset.raw()} {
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

    // Commits the step of the record at the index, builds T{} at its place,
    // and gives its Built (the records).  The owner then writes the fields of
    // the record through at().  The index is below the count, and the caller
    // claimed it, so no other thread builds or reads the record during the
    // call.  The door writes the front and the record, and no other field of
    // the table, so it is const and many threads call it on one table.  The
    // error is the refusal of the commit, such as enomem under strict
    // overcommit.  Complexity: the construction of T, and one mprotect for
    // each step that the commit adds.
    [[nodiscard]] ::foundation::core::Result<Built<T, Tag>, ::foundation::os::Errno>
    build(RecordIndex index) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(index.raw() < count_);
        std::size_t const end = std::size_t{index.raw()} * stride_ + sizeof(T);
        CRUCIBLE_TRY(grown, grow_(end));
        static_cast<void>(grown);
        static_cast<void>(::new(place_of_(index.raw())) T{});
        return Built<T, Tag>{index.raw()};
    }

    // The record of a Built of this table, as a Ref of the fresh brand of the
    // call.  The pack refuses each explicit template argument.  Complexity:
    // O(1), one multiply and one add.
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    [[nodiscard]] CRUCIBLE_INLINE ::foundation::core::Ref<T, ::foundation::brand::undeducible_brand_t<Fresh>>
    at(Built<T, Tag> built) const noexcept {
        T& record = *__builtin_bit_cast(T*, place_of_(built.index_));
        return ::foundation::core::RecordTableRefDoor::lend_<::foundation::brand::undeducible_brand_t<Fresh>>(record);
    }

private:
    // The address of the place of the record at the index.
    [[nodiscard]] CRUCIBLE_INLINE void* place_of_(std::uint32_t index) const noexcept {
        return __builtin_bit_cast(void*, first_ + std::uint64_t{index} * stride_);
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

    ::foundation::os::Reservation* const reservation_;
    std::size_t const offset_;
    std::size_t const stride_;
    std::size_t const count_;
    std::size_t const step_;
    std::uint64_t const first_;
    // The committed bytes of the section, from its first byte.  Each thread
    // that builds a record can raise it, so it is atomic and mutable.
    alignas(64) mutable ::foundation::core::Atomic<std::size_t> front_{0};
};

}  // namespace foundation::alloc
