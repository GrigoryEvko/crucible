// The compile-time checks of fixy/concurrent/SpscRing.h.

#include <fixy/concurrent/SpscRing.h>

#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/LendTable.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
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
template <bool IsTailFirst>
using Indexes = SpscIndexes<::foundation::SoleWriterProof<Writer, SpscProducerRole>,
                            ::foundation::SoleWriterProof<Writer, SpscConsumerRole>, IsTailFirst>;
template <class R>
inline constexpr bool keeps_the_empty_lines =
    ::foundation::core::detail::member_count(^^R) == 2
    && ::foundation::core::detail::member_offset_at(^^R, 0) == sizeof(Indexes<false>)
    && ::foundation::core::detail::base_offset_at(^^R, 1) == 0;
static_assert(sizeof(Indexes<false>) == 4 * 64 && sizeof(Indexes<true>) == 4 * 64);
static_assert(keeps_the_empty_lines<Ring<std::uint64_t, 256>> && keeps_the_empty_lines<Ring<std::uint8_t, 1>>
              && keeps_the_empty_lines<Ring<Triple, 16>>);

// The head stands two lines after the start of a ring of small items, and at the start of
// each other ring (the start of a page).
static_assert(offsetof(Indexes<true>, tail_) == 0 && offsetof(Indexes<true>, head_) == 2 * 64);
static_assert(offsetof(Indexes<false>, head_) == 0 && offsetof(Indexes<false>, tail_) == 2 * 64);
template <class T, bool IsTailFirst>
inline constexpr bool has_order =
    std::is_base_of_v<SpscIndexes<::foundation::SoleWriterProof<Ring<T, 64>, SpscProducerRole>,
                                  ::foundation::SoleWriterProof<Ring<T, 64>, SpscConsumerRole>, IsTailFirst>,
                      Ring<T, 64>>;
static_assert(has_order<std::uint64_t, true> && has_order<std::uint8_t, true> && has_order<Triple, false>);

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

// The first member of a position that defers is the kind of its consumer, which no pop stores, and
// each other member stands after the first 8 bytes.  A holder keeps the words that each pop loads
// in the first 8 bytes of their lines (the start of a position).
using ::foundation::core::detail::member_offset_at;
static_assert(member_offset_at(^^Plain::DeferredPosition, 0) == 0 && member_offset_at(^^Plain::DeferredPosition, 1) == 8
              && sizeof(Plain::DeferredPosition) <= 64);

// No static object holds a position with which a consumer pops, and the producer
// position can stand there (the pop inside a visit).
using ::foundation::core::states_mark;
static_assert(states_mark<Plain::ConsumerPosition, ^^::foundation::core::loan_key_mark>
              && states_mark<Plain::DeferredPosition, ^^::foundation::core::loan_key_mark>
              && !states_mark<Plain::ProducerPosition, ^^::foundation::core::loan_key_mark>);

// A body that holds a value of type Held.  It reaches no pop when Held is a sum or a
// position of another ring.  It reaches one through a position of its ring, also behind
// another class, and it can reach one through a pointer to void.
template <class Held>
struct HoldingBody final {
    Held held{};
    void operator()(::foundation::core::View<std::uint64_t const> items) const noexcept;
};
template <class Held>
inline constexpr bool is_visit_body =
    SpscRunBody<HoldingBody<Held>, std::uint64_t, Plain, Plain::ConsumerPosition, Plain::DeferredPosition>;
struct HoldsPosition final {
    Plain::ConsumerPosition& own;
};
static_assert(is_visit_body<std::uint64_t&> && is_visit_body<Ring<std::uint64_t, 128>::ConsumerPosition&>);
static_assert(!is_visit_body<Plain&> && !is_visit_body<Plain::ConsumerPosition&>
              && !is_visit_body<Plain::DeferredPosition&> && !is_visit_body<HoldsPosition&>);
static_assert(!is_visit_body<void*> && !is_visit_body<void* const&>);

// The facts of the ring as a part that holds items.  A visit lends a quarter of the ring.
using ::foundation::core::ElementCount;
static_assert(::foundation::alloc::StatesPlaces<Ring<int, 64>> && ::foundation::alloc::StatesPlaces<Ring<int, 1>>);
static_assert(Ring<int, 64>::place_facts()
              == ::foundation::alloc::PlaceFacts{.places = ElementCount{std::size_t{64}},
                                                 .order = ::foundation::alloc::EndOrder::first_in_first_out,
                                                 .held_by_ender = ElementCount{std::size_t{16}}});

}  // namespace detail::spsc_ring_checks

}  // namespace fixy::concurrent
