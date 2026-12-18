#pragma once

// The tokens of the records of a record table, and the view that reads them
// (the tokens).  foundation/alloc/RecordTable.h builds the records.
//
//   RecordIndex                   the index of a record in its table
//   Built<T, Tag>                 the index of a record that its table built:
//                                 only the build of the table, a link and the
//                                 voucher of the tag give one
//   RecordLink<T, Tag>            a Built or none in one word of 32 bits, for a
//                                 record that links another record
//   TaggedLink<T, Tag>            a link and a tag of 32 bits in one word of 64
//                                 bits: the head of a lock-free stack
//   RecordView<T, Tag>            the first record of a table: a copy of one
//                                 word that reads a record of a Built
//   record_stride_v<T, Tag>       the stride of the records of a tag: the
//                                 stride that the tag names, or sizeof(T)
//   view.at(built)                a Ref of the fresh brand of the call to a
//                                 built record
//   view.tail_of(built)           the first byte of the tail of a built record
//                                 as a number, for a tag with a stride above
//                                 the size of the record (the tail)
//   record_voucher<Tag>           the voucher of a tag, a class that gives the
//                                 Built of a record from a fact of its owner
//   LiveGeneration                the count of the ended lives of a record
//   CheckedBuilt<T, Tag>          a Built and the generation of its record at
//                                 the proof (the generations)
//   view.checked(built)           the CheckedBuilt of a live Built
//   view.check(checked)           the Built of a proof whose life goes on, or
//                                 none
//
// Built
//   A Built names a record that its table built, and at() takes only a Built
//   of its own tag, so no read reaches a record that no build built
//   (neg_record_table_built_from_number, neg_record_table_read_by_index).  A
//   Built has trivial copy constructors, so it passes in a register, and a
//   byte_seal of foundation/ByteSeal.h keeps std::bit_cast from building one
//   out of bytes.  The Tag keeps a Built of one table out of another table.
//
// Vouchers
//   An owner that builds the records of a whole unit at one claim knows that
//   each record of the unit is built when it holds a fact of the claim, such
//   as the owner entry of a chunk.  A tag names such an owner in the member
//   type voucher, and Built befriends that class: its doors give the Built of
//   a record from the fact, with no check at run time.  record_voucher<Tag>
//   gives void for a tag with no voucher, and a friend declaration of a type
//   that is no class is ignored.
//
// Links
//   A RecordLink holds a Built or none in 32 bits, the index plus one, so a
//   record of zero bytes holds none.  Only a Built or the empty link makes
//   one, so its word is the word of a built record, and a seal keeps
//   std::bit_cast from building one out of bytes.  A RecordLink and a
//   TaggedLink state the word protocol of foundation/core/Atomic.h: the cell
//   alone holds the key that turns a word back into a link, and each word of a
//   cell came from a link.  The state of an owner on OwnerCore is trivially
//   copyable, so it holds the plain word of a link, and the voucher of its
//   tag turns the word back into a Built.
//
// View
//   A view is the address of the first record of a table, and the stride is
//   a constant of its type, so a read is one multiply by a constant and one
//   add.  A view copies in one register, so a heap keeps a copy of the views
//   of its window for its fast paths, and the view holds the one read of the
//   records of a table.  Only the table makes a view, and the empty view reads
//   no record.
//
// Tail
//   A tag can name a stride above the size of its record.  The bytes after a
//   record in its stride are then its tail, and the build of the record
//   commits them.  The tail holds no object of the table: a heap slot keeps
//   the words of its bin stacks there, which its HeapState names as numbers.
//
// Generations
//   A table can give a record a new life after an earlier life ended, such
//   as the record of a span that went back to the stack of free records.  A
//   Built then names the record of each life.  A record that counts its lives
//   (CountsLives) holds a LiveGeneration and steps it at the end of each
//   life.  A CheckedBuilt keeps the generation of the record at its proof,
//   and the cold door view.check compares it with the generation of the
//   record: a proof of an ended life gives none.  The generation is 32 bits
//   and wraps, so a proof older than 2^32 lives of its record reads as live.
//   The record reads its generation with acquire order, so a check on one
//   thread sees the end of a life on another thread.  A CheckedBuilt is 64
//   bits, and Built stays 32 bits.
//
// This header is in the layer F0_primitives of utils/rule-table.txt, so the
// state of a heap and the records of a window hold its tokens.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Id.h>
#include <foundation/core/Ref.h>

#include <cstddef>
#include <concepts>
#include <cstdint>

namespace foundation::alloc {

template <class T, class Tag>
class RecordView;

namespace detail {

class RecordMint;

}  // namespace detail

}  // namespace foundation::alloc

namespace foundation::core {

// The door of a record view to the door of a Ref (the doors of the owners
// above foundation/core/Ref.h).  Its one member is private, and each record
// view and the mint of the tables are its friends.  The invariant: a view or
// a table lends only a record that the table built at the place of a Built,
// the record lives as long as the table, and the brand is the fresh brand of
// the call.  A home owner row of
// utils/rule-table.txt keeps this definition in this header.
class RecordTableRefDoor final : ::foundation::NoObject<RecordTableRefDoor> {
    template <class T, class Tag>
    friend class ::foundation::alloc::RecordView;
    friend class ::foundation::alloc::detail::RecordMint;

    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

}  // namespace foundation::core

namespace foundation::alloc {

template <class T, class Tag>
class Built;

template <class T, class Tag>
class RecordLink;

template <class T, class Tag>
class TaggedLink;

// The index of a record in its table.
struct RecordIndexTag final {};
using RecordIndex = ::foundation::core::Id<RecordIndexTag, std::uint32_t>;

// The count of the ended lives of a record (the generations).  It wraps at
// 2^32.
struct LiveGenerationTag final {};
using LiveGeneration = ::foundation::core::Id<LiveGenerationTag, std::uint32_t>;

// The generation after the end of one more life: the next count, which wraps
// at 2^32.
[[nodiscard]] constexpr LiveGeneration next_generation(LiveGeneration generation) noexcept {
    return LiveGeneration{generation.raw() + 1U};
}

// A record that counts its lives (the generations): live_generation() reads
// its generation, with acquire order.
template <class T>
concept CountsLives = requires(T const& record) {
    { record.live_generation() } noexcept -> std::same_as<LiveGeneration>;
};

// The stride of the records of a tag (the view): the member constant stride
// of the tag, or the size of the record.  A heap slot holds its HeapState and
// its bin stacks, so its tag names a stride above the size of the record.
template <class T, class Tag>
inline constexpr std::uint64_t record_stride_v = sizeof(T);

template <class T, class Tag>
    requires requires { Tag::stride; }
inline constexpr std::uint64_t record_stride_v<T, Tag> = Tag::stride;

namespace detail {

// The door of a record table to the private constructors of its tokens and
// of its view (Built, the view).  Its two doors are protected, and the record
// table of foundation/alloc/RecordTable.h derives from it.  A class outside
// the base cannot name a class of detail, by the rule owners, so no code
// outside the base makes a token through it.
class RecordMint {
protected:
    template <class T, class Tag>
    [[nodiscard]] static constexpr Built<T, Tag> mint_built_(std::uint32_t index) noexcept {
        return Built<T, Tag>{index};
    }

    template <class T, class Tag>
    [[nodiscard]] static constexpr RecordView<T, Tag> mint_view_(std::uint64_t first) noexcept {
        return RecordView<T, Tag>{first};
    }

    // The record of a Built through the read of the view of the table, as a
    // Ref of the brand.  The table lends it as a borrow of itself.
    template <::foundation::brand::IsBrand Brand, class T, class Tag>
    [[nodiscard]] CRUCIBLE_INLINE static ::foundation::core::Ref<T, Brand>
    lend_record_(RecordView<T, Tag> const& view CRUCIBLE_LIFETIMEBOUND, Built<T, Tag> built) noexcept {
        return ::foundation::core::RecordTableRefDoor::lend_<Brand>(view.record_of_(built));
    }
    template <::foundation::brand::IsBrand Brand, class T, class Tag>
    static void lend_record_(RecordView<T, Tag> const&& view, Built<T, Tag> built) =
        delete("a table lends a record as a borrow of its own view: a temporary view ends before the Ref");
};

}  // namespace detail

// The voucher of a tag (the vouchers): its member type voucher, or void.
template <class Tag>
struct record_voucher {
    using type = void;
};

template <class Tag>
    requires requires { typename Tag::voucher; }
struct record_voucher<Tag> {
    using type = typename Tag::voucher;
};

// The index of a record that its table built (Built).  A proof that one
// thread holds does not cross to another thread: a link of 32 bits carries a
// record between threads, through the cell of its owner.
template <class T, class Tag>
class[[= ::foundation::transfer::not_sendable{}]] Built final {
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
    friend class detail::RecordMint;
    friend class RecordLink<T, Tag>;
    friend typename record_voucher<Tag>::type;

    constexpr explicit Built(std::uint32_t index) noexcept : index_{index} {}

    std::uint32_t index_ = 0;
    // The assignments are user-provided, so std::bit_cast builds no Built from
    // bytes (foundation/ByteSeal.h), and a copy stays trivial.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A Built or none in one word of 32 bits (the links).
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

    // The word protocol of foundation/core/Atomic.h, so an Atomic holds a
    // link (the links).  Only the cell holds the key that turns a word back
    // into a link, and each word of a cell came from a link.
    using atomic_word_type = std::uint32_t;
    [[nodiscard]] constexpr std::uint32_t to_atomic_word() const noexcept { return word_; }
    [[nodiscard]] static constexpr RecordLink
    from_atomic_word(::foundation::core::atomic_word_key<RecordLink> const& /*key*/, std::uint32_t word) noexcept {
        return RecordLink{word};
    }

private:
    template <class, class>
    friend class TaggedLink;

    constexpr explicit RecordLink(std::uint32_t word) noexcept : word_{word} {}

    std::uint32_t word_ = 0;
    // The assignments are user-provided, so std::bit_cast builds no link from
    // bytes (foundation/ByteSeal.h), and a copy stays trivial.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The head of a lock-free stack of records: a link and a tag of 32 bits,
// which each move of the head raises (the links).  An Atomic holds it in one
// word of 64 bits, so one compare-and-swap moves the link and the tag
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

// A Built and the generation of its record at the proof (the generations).
// Only view.checked of a record that counts its lives makes one, and only
// view.check gives its Built back.  It holds a Built, whose assignments are
// user-provided, so std::bit_cast builds none from bytes, and its copy stays
// trivial.  A proof that one thread holds does not cross to another thread.
template <class T, class Tag>
class[[= ::foundation::transfer::not_sendable{}]] CheckedBuilt final {
public:
    [[nodiscard]] constexpr RecordIndex index() const noexcept { return built_.index(); }

    [[nodiscard]] constexpr LiveGeneration generation() const noexcept { return generation_; }

    [[nodiscard]] friend constexpr bool operator==(CheckedBuilt left, CheckedBuilt right) noexcept {
        return left.built_ == right.built_ && left.generation_ == right.generation_;
    }

private:
    friend class RecordView<T, Tag>;

    constexpr CheckedBuilt(Built<T, Tag> built, LiveGeneration generation) noexcept
        : built_{built}, generation_{generation} {}

    Built<T, Tag> built_;
    LiveGeneration generation_{};
};

// The first record of a table, with the stride of its tag (the view).  Only
// the table makes a view, and the empty view reads no record.
template <class T, class Tag>
class RecordView final {
public:
    // The bytes from one record to the next.
    static constexpr std::uint64_t kStride = record_stride_v<T, Tag>;

    // The empty view: the view of a heap before its claim.
    constexpr RecordView() noexcept = default;

    [[nodiscard]] constexpr bool is_empty() const noexcept { return first_ == 0; }

    // The record of a Built of the tag, as a Ref of the fresh brand of the
    // call.  The cold bodies of the static library foundation call it, so the
    // check of the view is a fatal invariant in each build.  The pack refuses
    // each explicit template argument.  Complexity: O(1), one multiply and
    // one add.
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    [[nodiscard]] CRUCIBLE_INLINE ::foundation::core::Ref<T, ::foundation::brand::undeducible_brand_t<Fresh>>
    at(Built<T, Tag> built) const noexcept {
        return ::foundation::core::RecordTableRefDoor::lend_<::foundation::brand::undeducible_brand_t<Fresh>>(
            record_of_(built));
    }

    // The proof of a live Built: the Built and the generation of its record
    // at the call (the generations).  Complexity: O(1), one acquire load.
    [[nodiscard]] CheckedBuilt<T, Tag> checked(Built<T, Tag> built) const noexcept
        requires CountsLives<T>
    {
        return CheckedBuilt<T, Tag>{built, record_of_(built).live_generation()};
    }

    // The Built of the proof when its record still holds the generation of the
    // proof, or none when the life of the proof ended (the generations).  The
    // door is cold: a holder that keeps a proof past a free of its record
    // checks it once before a read.  Complexity: O(1), one acquire load.
    [[nodiscard]] CRUCIBLE_COLD ::foundation::core::Option<Built<T, Tag>>
    check(CheckedBuilt<T, Tag> checked) const noexcept
        requires CountsLives<T>
    {
        if (record_of_(checked.built_).live_generation() != checked.generation_) return ::foundation::core::none;
        return ::foundation::core::Option<Built<T, Tag>>::some(checked.built_);
    }

    // The first byte of the tail of a built record, as a number: the bytes
    // after the record in its stride, which the build committed with it (the
    // tail).  Only a tag with a stride above the size of the record has a
    // tail.  The number is no pointer: its owner keeps the words of an
    // allocator in it, such as the bin stacks of a heap slot.  Complexity:
    // O(1), one multiply and two adds.
    [[nodiscard]] std::uint64_t tail_of(Built<T, Tag> built) const noexcept
        requires(kStride > sizeof(T))
    {
        CRUCIBLE_FATAL_INVARIANT(first_ != 0);
        return first_ + std::uint64_t{built.index().raw()} * kStride + sizeof(T);
    }

private:
    friend class detail::RecordMint;

    constexpr explicit RecordView(std::uint64_t first) noexcept : first_{first} {}

    // The one read of the records of a table: the record of a Built.  The
    // cold bodies of the static library foundation call it, so the check of
    // the view is a fatal invariant in each build.
    [[nodiscard]] CRUCIBLE_INLINE T& record_of_(Built<T, Tag> built) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(first_ != 0);
        return *__builtin_bit_cast(T*, first_ + std::uint64_t{built.index().raw()} * kStride);
    }

    std::uint64_t first_ = 0;
    // The assignments are user-provided, so std::bit_cast builds no view from
    // bytes (foundation/ByteSeal.h), and a copy stays trivial.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

}  // namespace foundation::alloc
