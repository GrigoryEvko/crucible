// The compile-time checks of fixy/concurrent/SpscRing.h.

#include <fixy/concurrent/SpscRing.h>

#include <foundation/core/Equatable.h>
#include <foundation/core/Scalar.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent {

namespace detail::spsc_ring_checks {

// A value of 12 bytes, whose size does not divide the line.
struct Triple final {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    std::uint32_t third = 0;
};

// The owner of the rings of the checks (the proofs).  Each ring names an owner
// class, so a ring of a void owner names no type.
struct CheckOwner final {};
template <class Owner>
concept NamesSpscRingOf = requires { typename SpscRing<int, 8, Owner>; };
static_assert(NamesSpscRingOf<CheckOwner> && !NamesSpscRingOf<void> && !NamesSpscRingOf<int>);

// The lines of the ring: the head, one empty line, the tail, one empty line, and
// then the cells to the end of their last line (the empty lines of
// fixy/concurrent/SpscRing.h).  The ring holds no padding byte, so a list of many
// rings compiles.
template <class T, std::size_t Capacity>
using Ring = SpscRing<T, Capacity, CheckOwner>;
template <class R>
inline constexpr bool has_no_padding_byte = ::foundation::core::PaddedListFits<R, 4096>;

// The cells end at the end of a line, so no tail pad follows them: 16 cells of
// a value whose size divides the line, and 16 cells of one whose size does not.
static_assert(sizeof(Ring<std::uint32_t, 16>) == 5 * 64 && has_no_padding_byte<Ring<std::uint32_t, 16>>);
static_assert(sizeof(Ring<Triple, 16>) == 7 * 64 && has_no_padding_byte<Ring<Triple, 16>>);
static_assert(sizeof(Ring<std::uint64_t, 256>) == 36 * 64 && has_no_padding_byte<Ring<std::uint64_t, 256>>);

// The cells end inside a line, so a tail pad fills it: 8 cells of a value whose
// size divides the line, and 4 cells of one whose size does not.
static_assert(sizeof(Ring<std::uint32_t, 8>) == 5 * 64 && has_no_padding_byte<Ring<std::uint32_t, 8>>);
static_assert(sizeof(Ring<Triple, 4>) == 5 * 64 && has_no_padding_byte<Ring<Triple, 4>>);
static_assert(sizeof(Ring<std::uint8_t, 1>) == 5 * 64 && has_no_padding_byte<Ring<std::uint8_t, 1>>);

// A ring has two published indexes, each with an empty line after it, and then the cells
// and the bytes after them.  The empty lines keep the line of each index apart from the
// next line that a side writes.  Without the line after the head, single pops against
// single pushes keep less than half of their rate, so a change of this order needs the
// rows of the bench again.
struct Writer final {};
template <SpscIndexOrder Order>
using Indexes = SpscIndexes<::foundation::SoleWriterProof<Writer, SpscProducerRole>,
                            ::foundation::SoleWriterProof<Writer, SpscConsumerRole>, Order>;
using HeadFirst = Indexes<SpscIndexOrder::head_first>;
using TailFirst = Indexes<SpscIndexOrder::tail_first>;
using HeadAfterLines = Indexes<SpscIndexOrder::head_after_lines>;
struct Pair final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};
template <class R, class Order>
inline constexpr bool keeps_the_empty_lines = ::foundation::core::detail::member_count(^^R) == 2
                                           && ::foundation::core::detail::member_offset_at(^^R, 0) == sizeof(Order)
                                           && ::foundation::core::detail::base_offset_at(^^R, 1) == 0;
static_assert(sizeof(HeadFirst) == 4 * 64 && sizeof(TailFirst) == 4 * 64 && sizeof(HeadAfterLines) == 6 * 64);
static_assert(keeps_the_empty_lines<Ring<std::uint64_t, 256>, TailFirst>
              && keeps_the_empty_lines<Ring<std::uint8_t, 1>, TailFirst>
              && keeps_the_empty_lines<Ring<Triple, 16>, HeadFirst>
              && keeps_the_empty_lines<Ring<Pair, 16>, HeadAfterLines>);
static_assert(sizeof(Ring<Pair, 16>) == 10 * 64 && has_no_padding_byte<Ring<Pair, 16>>);

// The head stands two lines after the start of a ring of items of at most 8 bytes and of 16
// bytes, and at the start of each other ring (the start of a page).
static_assert(offsetof(TailFirst, tail_) == 0 && offsetof(TailFirst, head_) == 2 * 64);
static_assert(offsetof(HeadAfterLines, head_) == 2 * 64 && offsetof(HeadAfterLines, tail_) == 4 * 64);
static_assert(offsetof(HeadFirst, head_) == 0 && offsetof(HeadFirst, tail_) == 2 * 64);
template <class T, SpscIndexOrder Order>
inline constexpr bool has_order =
    std::is_base_of_v<SpscIndexes<::foundation::SoleWriterProof<Ring<T, 64>, SpscProducerRole>,
                                  ::foundation::SoleWriterProof<Ring<T, 64>, SpscConsumerRole>, Order>,
                      Ring<T, 64>>;
static_assert(has_order<std::uint64_t, SpscIndexOrder::tail_first>
              && has_order<std::uint8_t, SpscIndexOrder::tail_first> && has_order<Triple, SpscIndexOrder::head_first>
              && has_order<Pair, SpscIndexOrder::head_after_lines>);

// A position moves with its holder and does not copy.  The position of a
// consumer that defers does not move either, because its own tail can lie ahead
// of the published tail (the positions).
using Plain = Ring<std::uint64_t, 256>;
static_assert(std::is_nothrow_move_constructible_v<Plain::ProducerPosition>
              && !std::is_copy_constructible_v<Plain::ProducerPosition>);
static_assert(std::is_nothrow_move_constructible_v<Plain::ConsumerPosition>
              && !std::is_copy_constructible_v<Plain::ConsumerPosition>);
static_assert(!std::is_move_constructible_v<Plain::DeferredPosition>
              && !std::is_copy_constructible_v<Plain::DeferredPosition>);

}  // namespace detail::spsc_ring_checks

}  // namespace fixy::concurrent
