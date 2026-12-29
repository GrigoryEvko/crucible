// The compile-time checks of foundation/core/ByteFacts.h.

#include <foundation/core/ByteFacts.h>

#include <foundation/Quarantine.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/ByteMarks.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/HandoffSlot.h>
#include <foundation/core/List.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/RingCells.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/SegmentList.h>
#include <foundation/core/SmallList.h>
#include <foundation/core/Zeroize.h>

#include <cstddef>
#include <cstdint>
#include <meta>

// The classes of a caller, outside the base.  No mark of an owner or of a cell
// counts on them.
namespace byte_facts_caller {

union Untagged {
    std::uint32_t word;
    float real;
};
struct HoldsUntagged {
    std::uint64_t first = 0;
    Untagged part{};
};
struct Root {
    int number = 0;
};
struct WithVirtualBase : virtual Root {
    int own = 0;
};
struct WithTable final {
    virtual void act() {}
    int number = 0;
};
struct[[= ::foundation::transfer::payload_cell{}]] ClaimsToBeACell {
    std::uint64_t word = 0;
};
struct CountsOutsideTheBase {
    std::size_t count = 0;
};

}  // namespace byte_facts_caller

namespace foundation::core::detail::byte_facts_checks {

using enum ByteKind;

// The kinds of a type, and true when they are these ones alone.
template <class T>
inline constexpr ByteFacts facts_of = read_byte_facts_(^^T);
template <class T>
[[nodiscard]] consteval bool is_only(ByteKinds kinds) {
    return facts_of<T>.kinds == kinds;
}

// ── The kinds of a leaf ────────────────────────────────────────────────

enum class Closed : std::uint8_t {
    first,
    second
};
enum class[[= open_values{}]] Open : std::uint8_t {
    first
};
using Lanes = std::int32_t __attribute__((vector_size(16)));
using RealLanes = float __attribute__((vector_size(16)));
// A class with one complex number, as the standard library holds it.
template <class Number>
struct Wave {
    Number number{};
};
__extension__ using NarrowWave = Wave<_Complex float>;
__extension__ using WideWave = Wave<_Complex long double>;

static_assert(is_only<int>(any_value) && is_only<std::byte>(any_value) && is_only<Open>(any_value));
static_assert(is_only<bool>(checked_value) && is_only<Closed>(checked_value));
static_assert(is_only<float>(real_value) && is_only<double>(real_value));
static_assert(is_only<int*>(address) && is_only<void (*)()>(address) && is_only<int&>(address));
static_assert(is_only<decltype(nullptr)>(unnamed_padding), "no byte of a null pointer holds its value");
static_assert(is_only<Lanes>(any_value) && is_only<RealLanes>(real_value), "a vector has the kind of its lane");
static_assert(is_only<NarrowWave>(real_value) && facts_of<NarrowWave>.run_count() == 1,
              "a complex number has the kind of its two parts");
static_assert(facts_of<WideWave>.holds(real_value) && facts_of<WideWave>.holds(unnamed_padding),
              "each part of a wide complex number has padding bits of its own");
static_assert(is_only<int[3][4]>(any_value) && is_only<int const volatile>(any_value));

// ── The runs of a class ────────────────────────────────────────────────

// True when the run at the index has this place and these kinds.
template <class T>
[[nodiscard]] consteval bool has_run(std::size_t index, std::size_t first, std::size_t bytes, std::size_t count,
                                     ByteKinds kinds) {
    ByteRun const run = facts_of<T>.run(index);
    return run.first == first && run.bytes == bytes && run.count == count && run.kinds == kinds;
}

struct WithGap {
    std::uint8_t tag = 0;
    std::uint32_t word = 0;
    std::uint8_t tail = 0;
};
static_assert(facts_of<WithGap>.run_count() == 5 && facts_of<WithGap>.holds(unnamed_padding));
static_assert(has_run<WithGap>(0, 0, 1, 1, any_value) && has_run<WithGap>(1, 1, 3, 1, unnamed_padding));
static_assert(has_run<WithGap>(2, 4, 4, 1, any_value) && has_run<WithGap>(3, 8, 1, 1, any_value));
static_assert(has_run<WithGap>(4, 9, 3, 1, unnamed_padding));

struct WithNamedPad {
    double value = 0.0;
    std::uint8_t tag = 0;
    [[= pad_part{}]] FixedArray<std::uint8_t, 7> pad{};
};
static_assert(is_only<WithNamedPad>(real_value | any_value | named_padding));
static_assert(has_run<WithNamedPad>(2, 9, 7, 1, named_padding));
// The mark hides neither the gap of a member nor its address.
struct WithFalsePads {
    [[= pad_part{}]] WithGap gap{};
    [[= pad_part{}]] View<int const> view{};
};
static_assert(facts_of<WithFalsePads>.holds(unnamed_padding) && facts_of<WithFalsePads>.holds(borrow)
              && !facts_of<WithFalsePads>.holds(named_padding));

// A run of a class names it, and a run of an array counts its elements.
struct Nested {
    WithGap gap{};
    std::uint32_t word = 0;
};
static_assert(facts_of<Nested>.run_count() == 2 && facts_of<Nested>.run(0).part == ^^WithGap);
static_assert(has_run<Nested>(1, 12, 4, 1, any_value) && facts_of<Nested>.run(1).part == std::meta::info{});
// The slots of a list of four elements are a run of four.  The empty member of
// their union has no run.
using FourSlots = ListSlots<std::uint32_t, 4>;
static_assert(has_run<FourSlots>(0, 0, 4, 4, any_value | alternative | slot));

// Bit-fields that touch make one run, and a bit that no field holds has no
// name.  An unnamed field names nothing.
struct FullWord {
    std::uint32_t low : 12 = 0;
    std::uint32_t high : 20 = 0;
};
struct ShortWord {
    std::uint32_t low : 12 = 0;
    std::uint32_t high : 19 = 0;
};
struct SkippedBits {
    std::uint32_t low : 4 = 0;
    std::uint32_t : 8;
    std::uint32_t high : 20 = 0;
};
struct SkippedBytes {
    std::uint32_t low : 8 = 0;
    std::uint32_t : 16;
    std::uint32_t high : 8 = 0;
};
static_assert(is_only<FullWord>(any_value) && facts_of<FullWord>.run_count() == 1);
static_assert(has_run<FullWord>(0, 0, 4, 1, any_value));
static_assert(is_only<ShortWord>(any_value | unnamed_padding) && facts_of<ShortWord>.run_count() == 1);
static_assert(is_only<SkippedBits>(any_value | unnamed_padding));
static_assert(facts_of<SkippedBytes>.run_count() == 3 && has_run<SkippedBytes>(1, 1, 2, 1, unnamed_padding));
// The third byte holds four bits of the gap and four bits of the field.
struct SkippedToMiddle {
    std::uint32_t low : 8 = 0;
    std::uint32_t : 12;
    std::uint32_t high : 12 = 0;
};
static_assert(has_run<SkippedToMiddle>(1, 1, 1, 1, unnamed_padding)
              && has_run<SkippedToMiddle>(2, 2, 2, 1, any_value | unnamed_padding));

// An empty base and an empty member hold no byte.  An empty class alone, and
// each element of an array of one, holds a byte with no name.
struct Empty {};
struct WithEmptyParts : Empty {
    [[no_unique_address]] Empty nothing{};
    std::uint64_t word = 0;
};
static_assert(is_only<WithEmptyParts>(any_value) && facts_of<WithEmptyParts>.run_count() == 1);
static_assert(is_only<Empty>(unnamed_padding) && is_only<Empty[4]>(unnamed_padding));
static_assert(has_run<ListSlots<Empty, 4>>(0, 0, 1, 4, unnamed_padding | alternative | slot));

// The tail of a base that is no plain old class can hold a member of the
// derived class.  The byte then has a name in one of the two, and the record
// keeps the answer of the base.
struct BaseWithTail {
    BaseWithTail() = default;
    std::uint32_t word = 0;
    std::uint8_t tag = 0;

private:
    std::uint8_t second_tag_ = 0;
};
struct FillsTheTail : BaseWithTail {
    std::uint8_t own = 0;
};
static_assert(facts_of<FillsTheTail>.holds(unnamed_padding));

// A class with more runs than the record keeps near has them in its wide rows.
struct ManyRuns {
    std::uint8_t a0 = 0, a1 = 0, a2 = 0, a3 = 0, a4 = 0, a5 = 0, a6 = 0, a7 = 0, a8 = 0, a9 = 0;
    std::uint8_t b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0, b7 = 0, b8 = 0;
    bool last = false;
};
static_assert(facts_of<ManyRuns>.run_count() == 20 && 20 > near_run_room);
static_assert(has_run<ManyRuns>(0, 0, 1, 1, any_value) && has_run<ManyRuns>(19, 19, 1, 1, checked_value));

// ── Unions and sums ────────────────────────────────────────────────────

using byte_facts_caller::HoldsUntagged;
using byte_facts_caller::Untagged;
static_assert(facts_of<Untagged>.stops.meets(ByteStop::open_union));
static_assert(facts_of<HoldsUntagged>.stops.meets(ByteStop::open_union)
              && facts_of<HoldsUntagged>.stop_class == ^^byte_facts_caller::Untagged);
static_assert(is_only<Untagged>(any_value | real_value | alternative));
// Each member fills the union.  But nothing tells which one lives, so the gates
// of foundation/core/Scalar.h give the closed answers.
template <class T>
inline constexpr bool has_closed_answers = !has_no_padding_bit_at(^^T) && !is_plain_at(^^T);
static_assert(has_closed_answers<Untagged> && has_closed_answers<HoldsUntagged>);

// A shorter member leaves the bytes after it with no name, and so does an empty
// one.  A fill of the whole union names them.
template <class First, class Second>
union[[= closed_tag{}]] EitherOf {
    First first;
    Second second;
};
using ShortOrLong = EitherOf<std::uint32_t, std::uint64_t>;
using NothingOrWord = EitherOf<Empty, std::uint64_t>;
using FilledWord = EitherOf<ZeroWords<std::uint64_t, 1>, std::uint32_t>;
static_assert(facts_of<ShortOrLong>.holds(unnamed_padding) && facts_of<NothingOrWord>.holds(unnamed_padding));
static_assert(is_only<FilledWord>(named_padding | any_value | alternative | sum_tag));

using TwoWords = Record<std::uint64_t, std::uint64_t>;
static_assert(facts_of<Option<std::uint64_t>>.holds(sum_tag)
              && !facts_of<Option<std::uint64_t>>.holds(unnamed_padding));
static_assert(facts_of<Option<TwoWords>>.holds(unnamed_padding), "a wide sum writes nothing after a short payload");
static_assert(facts_of<OneOf<std::uint64_t, std::uint32_t>>.holds(named_padding));
static_assert(facts_of<OneOf<std::uint64_t, std::uint32_t>>.stops.is_empty());
static_assert(!facts_of<TwoWords>.holds(sum_tag | alternative));

// The count of a list tells which slots hold an element, so its union stops no
// build.
static_assert(byte_facts_of(^^FixedList<int, 4>).holds(slot) && !facts_of<FixedList<int, 4>>.holds(sum_tag));
static_assert(byte_facts_of(^^FixedList<WithGap, 4>).holds(unnamed_padding));
static_assert(byte_facts_of(^^SmallList<int, 4>).holds(slot));

// Each bit of a full bit-field, of a filled sum and of a list of words has a
// name.  None of them is plain, so no door reads such a value from its bytes.
template <class T>
inline constexpr bool names_bits_alone = has_no_padding_bit_at(^^T) && !is_plain_at(^^T);
static_assert(names_bits_alone<FullWord> && names_bits_alone<OneOf<std::uint64_t, std::uint32_t>>
              && names_bits_alone<FixedList<std::uint32_t, 4>>);

// The holder of such a union is a class of the base, and an unsigned member of
// it can count each slot.
struct CountsInAByte {
    std::uint8_t count = 0;
};
struct CountsWithASign {
    int count = 0;
};
struct CountsWithABool {
    bool count = false;
};
template <class Holder>
[[nodiscard]] consteval bool counts_slots(std::size_t slots) {
    FoldedClass holder{};
    static_cast<void>(holder.read(^^Holder));
    return counts_slots_(holder, slots);
}
static_assert(counts_slots<CountsInAByte>(255) && !counts_slots<CountsInAByte>(256));
static_assert(!counts_slots<CountsWithASign>(4) && !counts_slots<CountsWithABool>(1) && !counts_slots<Empty>(1));
static_assert(!counts_slots<byte_facts_caller::CountsOutsideTheBase>(4));

// ── The words of a borrow, an owner and a cell ─────────────────────────

struct BrandOne final {};
struct BrandTwo final {};
static_assert(facts_of<Ref<int, BrandOne>>.holds(borrow) && !facts_of<Ref<int, BrandOne>>.holds(address | owner));
static_assert(facts_of<View<int const>>.holds(borrow) && facts_of<View<int const>>.storage.is_empty());
static_assert(facts_of<Ref<int, BrandOne>>.kinds == facts_of<Ref<int, BrandTwo>>.kinds);
static_assert(ByteFold<ByteFacts>::key == FactKey::brand_free
                  && brand_free_type_(^^Ref<int, BrandOne>) == brand_free_type_(^^Ref<int, BrandTwo>),
              "all brands of a class share one record");

static_assert(is_only<Box<int>>(owner) && facts_of<Box<int>>.storage == OwnedStorage::counted);
static_assert(facts_of<FixedHeapArray<int, 8>>.storage == OwnedStorage::counted);
static_assert(facts_of<HeapArray<int>>.storage == OwnedStorage::uncounted && facts_of<HeapArray<int>>.holds(owner));
static_assert(facts_of<SegmentList<int>>.storage == OwnedStorage::uncounted);
static_assert(facts_of<SmallList<int, 4>>.storage == OwnedStorage::uncounted);
static_assert(facts_of<FixedArray<int, 4>>.storage.is_empty() && facts_of<int*>.storage.is_empty());
// The storage of an owner can lead back to the class that holds it.  The record
// speaks of the own bytes, so it ends there.
struct ListNode {
    std::uint64_t value = 0;
    Option<Box<ListNode>> next = none;
};
static_assert(is_only<ListNode>(any_value | owner) && facts_of<ListNode>.storage == OwnedStorage::counted);
// An owner that holds other owners in its own bytes keeps the storage of each.
using TwoOwners = Record<Box<int>, HeapArray<int>>;
static_assert(facts_of<TwoOwners>.owns_storage(OwnedStorage::counted)
              && facts_of<TwoOwners>.owns_storage(OwnedStorage::uncounted));
static_assert(facts_of<FixedList<Box<int>, 4>>.storage == OwnedStorage::counted);

static_assert(is_only<Atomic<std::uint64_t>>(any_value | shared));
static_assert(facts_of<Atomic<std::uint64_t>>.movement == ByteMovement::stays);

// The gate of the doors with plain accesses finds a cell of threads in an array and in
// a private member.  A key class deletes its copies too, and it holds no cell, so
// zeroize_bytes takes it.
class KeepsACell {
    [[maybe_unused]] Atomic<std::uint32_t> cell_{};
};
struct KeyOfFourWords {
    KeyOfFourWords(KeyOfFourWords const&) = delete("a key of the check does not copy");
    KeyOfFourWords& operator=(KeyOfFourWords const&) = delete("a key of the check does not copy");
    FixedArray<std::uint64_t, 4> words{};
};
template <class T>
constexpr bool can_zeroize = requires(T& object) { zeroize_bytes(object); };
static_assert(HoldsSharedCell<Atomic<std::uint32_t>> && HoldsSharedCell<FixedArray<Atomic<std::uint32_t>, 3>>);
static_assert(HoldsSharedCell<KeepsACell>);
static_assert(!can_zeroize<Atomic<std::uint32_t>> && !can_zeroize<KeepsACell>);
// A cell that one thread hands to the next one is of the kind handed.
static_assert(HoldsSharedCell<RingCell<std::uint64_t>> && HoldsSharedCell<RingCells<std::uint64_t, 8>>);
static_assert(!HoldsSharedCell<KeyOfFourWords> && can_zeroize<KeyOfFourWords>);
static_assert(!HoldsSharedCell<std::uint32_t> && can_zeroize<std::uint32_t>);
static_assert(is_only<byte_facts_caller::ClaimsToBeACell>(any_value), "a mark of a cell counts only in the base");

// The number of a resource of the kernel.
class[[= ::foundation::transfer::owns_by_number{}]] OwnsNumber {
    int number_ = -1;
};
static_assert(is_only<OwnsNumber>(handle));

// Raw words hold a value of the type argument of their class.
struct Filler final {};
struct Role final {};
static_assert(facts_of<HandoffSlot<WithGap, Filler, Role>>.holds(slot));
static_assert(facts_of<HandoffSlot<WithGap, Filler, Role>>.holds(unnamed_padding));
static_assert(facts_of<HandoffSlot<Box<int>, Filler, Role>>.holds(owner));

// ── A closure ──────────────────────────────────────────────────────────

inline constexpr auto closure = [number = 5, is_set = true] { return is_set ? number : 0; };
static_assert(facts_of<decltype(closure)>.holds(checked_value) && facts_of<decltype(closure)>.holds(unnamed_padding));

// ── The source ─────────────────────────────────────────────────────────

class[[= secret_payload{}]] Key {
    std::uint64_t word_ = 0;

public:
    constexpr Key() noexcept = default;
    Key(Key const&) = delete;
    Key& operator=(Key const&) = delete;
    constexpr Key(Key&& other) noexcept : word_{other.word_} { zeroize_bytes(other.word_); }
    constexpr Key& operator=(Key&& other) noexcept {
        word_ = other.word_;
        zeroize_bytes(other.word_);
        return *this;
    }
    constexpr ~Key() { zeroize_bytes(word_); }
};
static_assert(facts_of<Key>.comes_from(ByteSource::secret));
static_assert(facts_of<Record<int, FixedList<Key, 2>>>.comes_from(ByteSource::secret));
static_assert(facts_of<HandoffSlot<Key, Filler, Role>>.comes_from(ByteSource::secret));
static_assert(!facts_of<Key*>.comes_from(ByteSource::secret) && !facts_of<Box<Key>>.comes_from(ByteSource::secret),
              "the storage of a Box is no byte of the Box");

struct WithSeal {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal{};
    std::uint64_t word = 0;
};
static_assert(facts_of<WithSeal>.sources == ByteSource::sealed, "an empty seal tells about the class that holds it");
static_assert(facts_of<WithGap>.sources.is_empty());

template <bool IsOutside>
struct[[= outside_when<IsOutside>{}]] Carrier {
    std::uint32_t word = 0;
};
struct HoldsCarrier {
    Carrier<false> own{};
    Carrier<true> foreign{};
};
static_assert(OutsideData<Carrier<true>> && OutsideData<HoldsCarrier> && !OutsideData<Carrier<false>>);
static_assert(!OutsideData<std::uint32_t> && !OutsideData<Box<Carrier<true>>>);

// ── The movement ───────────────────────────────────────────────────────

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[no-copy-starts-with-bytes](open-field): the life of a class with a deleted copy starts with its bytes only with a trivial default constructor, so its field has no initializer")
struct NoCopy {
    int value;
    NoCopy() = default;
    NoCopy(NoCopy const&) = delete;
    NoCopy& operator=(NoCopy const&) = default;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
// Only its holder can copy the part.  So the part alone has no copy that a door
// can call, and the holder copies as bytes.
struct CopiesItsPart;
class CopiedByItsHolder {
    friend struct CopiesItsPart;
    std::uint32_t value_ = 0;
    CopiedByItsHolder(CopiedByItsHolder const&) = default;
    CopiedByItsHolder& operator=(CopiedByItsHolder const&) = default;

public:
    CopiedByItsHolder() = default;
};
struct CopiesItsPart {
    CopiedByItsHolder part{};
};
static_assert(facts_of<CopiedByItsHolder>.movement != ByteMovement::as_bytes);
static_assert(facts_of<WithGap>.movement == ByteMovement::as_bytes);
static_assert(facts_of<NoCopy>.movement == ByteMovement::deleted_copy);
static_assert(facts_of<CopiesItsPart>.movement == ByteMovement::as_bytes);
static_assert(facts_of<Box<int>>.movement == ByteMovement::by_code);
static_assert(facts_of<int[4]>.movement == ByteMovement::deleted_copy
              && facts_of<void>.movement == ByteMovement::stays);

// ── A table of the program ─────────────────────────────────────────────

using byte_facts_caller::WithTable;
using byte_facts_caller::WithVirtualBase;
static_assert(facts_of<WithTable>.stops.meets(ByteStop::table_pointer) && facts_of<WithTable>.holds(address));
static_assert(facts_of<WithVirtualBase>.stops.meets(ByteStop::table_pointer), "a virtual base needs a table too");
static_assert(!std::meta::is_polymorphic_type(^^byte_facts_caller::WithVirtualBase));

// ── What the runs do not show ──────────────────────────────────────────

static_assert(facts_of<FullWord>.shapes == ByteShape::bit_field && facts_of<WithGap>.shapes.is_empty());
// An empty member tells its type alone.  An empty base holds nothing.
struct WithDoors : Empty {
    std::uint64_t word = 0;
};
static_assert(facts_of<WithEmptyParts>.shapes == ByteShape::empty_member && facts_of<WithDoors>.shapes.is_empty());
static_assert(facts_of<FixedArray<Empty, 2>>.shapes == ByteShape::empty_member);
// Only a door gives a token, so only a door gives a value that holds one, also
// as a base and in an array.
class Token {
    constexpr Token() noexcept {}
    friend struct TokenDoor;
};
struct WithToken {
    [[no_unique_address]] Token token;
    std::uint64_t word = 0;
};
struct FromToken : Token {
    std::uint64_t word = 0;
};
static_assert(std::meta::is_empty_type(^^Token) && facts_of<WithToken>.sources == ByteSource::sealed);
static_assert(facts_of<FromToken>.sources == ByteSource::sealed && facts_of<WithEmptyParts>.sources.is_empty());
static_assert(facts_of<ListSlots<Token, 2>>.sources.meets(ByteSource::sealed));

// A class that hides its state, also a specialization, gives a stop that the
// gates of Scalar.h read as no.  The name of the class stays with it, whatever
// other stop comes before it.
struct OnlyUnnamedBits {
    std::uint32_t : 32;
};
template <class Tag>
struct TaggedUnnamedBits {
    std::uint32_t : 32;
};
struct HidesDeeper {
    Untagged part{};
    OnlyUnnamedBits hidden{};
};
template <class T>
inline constexpr ByteFacts each_facts_of = read_each_byte_facts_(^^T);
static_assert(each_facts_of<OnlyUnnamedBits>.stops == ByteStop::hidden_state
              && each_facts_of<OnlyUnnamedBits>.kinds == unnamed_padding);
static_assert(each_facts_of<HidesDeeper>.comes_from(ByteSource::secret)
                  && each_facts_of<HidesDeeper>.comes_from(ByteSource::sealed)
                  && each_facts_of<HidesDeeper>.comes_from(ByteSource::outside),
              "what a class hides can have each source, so each gate stays closed");
static_assert(each_facts_of<TaggedUnnamedBits<int>>.stops == ByteStop::hidden_state);
static_assert(each_facts_of<HidesDeeper>.stops.meets(ByteStop::hidden_state)
              && each_facts_of<HidesDeeper>.stops.meets(ByteStop::open_union)
              && each_facts_of<HidesDeeper>.stop_class == ^^OnlyUnnamedBits);

}  // namespace foundation::core::detail::byte_facts_checks
