// The compile-time checks of foundation/core/CopyElement.h.

#include <foundation/core/CopyElement.h>

#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/core/DataAddress.h>
#include <foundation/core/HandoffSlot.h>
#include <foundation/core/Id.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/List.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Text.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::copy_element_checks {

// ── The kind of one element ────────────────────────────────────────────

struct Plain {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};
// A gap between two members, and a gap after the last one.
struct WithGap {
    std::uint8_t tag = 0;
    std::uint32_t word = 0;
};
struct WithTail {
    double value = 0.0;
    std::uint8_t tag = 0;
};
// The same bytes, each one with a name.
struct WithNamedPad {
    double value = 0.0;
    std::uint8_t tag = 0;
    [[= pad_part{}]] FixedArray<std::uint8_t, 7> pad{};
};
// Two bit-fields that fill their word, and two that leave a gap.
struct FullWord {
    std::uint32_t low : 7 = 0;
    std::uint32_t high : 25 = 0;
};
struct ShortWord {
    std::uint32_t low : 7 = 0;
    std::uint32_t high : 20 = 0;
};
struct Empty {};
// A record with an address among its parts.
using HoldsAddress = Record<int*, int>;
// A class that is trivially copyable, although it deletes its copy
// constructor or its assignment.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[life-starts-with-bytes](open-field): the life of a class with a deleted copy starts with its bytes only with a trivial default constructor, so its field has no initializer")
struct NoCopy {
    int value;
    NoCopy() = default;
    NoCopy(NoCopy const&) = delete;
    NoCopy& operator=(NoCopy const&) = default;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
struct NoAssignment {
    int const value = 0;
};
static_assert(std::is_trivially_copyable_v<NoCopy> && std::is_trivially_copyable_v<NoAssignment>);
struct CountsItsCopies {
    int value = 0;
    CountsItsCopies() = default;
    CountsItsCopies(CountsItsCopies const& other) noexcept : value{other.value + 1} {}
    CountsItsCopies& operator=(CountsItsCopies const&) = default;
};
// A class of a secret, with the shape that HoldsSecret asks for.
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
// The authority of the words of a Box, and the cell of such a word: an owner
// that is trivially copyable.
class Authority final {};
using OwnerWord = BoxCell<int, Authority>;
static_assert(std::is_trivially_copyable_v<OwnerWord> && HoldsNoBorrow<OwnerWord>);
struct IdTag;

static_assert(copy_kind_v<std::uint8_t> == CopyKind::byte_copy && copy_kind_v<bool> == CopyKind::byte_copy);
static_assert(copy_kind_v<float> == CopyKind::byte_copy && copy_kind_v<CopyKind> == CopyKind::byte_copy);
static_assert(copy_kind_v<Plain> == CopyKind::byte_copy && copy_kind_v<WithNamedPad> == CopyKind::byte_copy);
static_assert(copy_kind_v<FullWord> == CopyKind::byte_copy);
static_assert(copy_kind_v<Id<IdTag, std::uint32_t>> == CopyKind::byte_copy);
static_assert(copy_kind_v<int const> == CopyKind::not_byte_copy);
static_assert(copy_kind_v<int volatile> == CopyKind::not_byte_copy);
static_assert(copy_kind_v<Plain const> == CopyKind::not_byte_copy && copy_kind_v<void> == CopyKind::not_byte_copy);
static_assert(copy_kind_v<CountsItsCopies> == CopyKind::not_byte_copy);
static_assert(copy_kind_v<Box<int>> == CopyKind::not_byte_copy);
static_assert(copy_kind_v<NoCopy> == CopyKind::deleted_copy);
static_assert(copy_kind_v<NoAssignment> == CopyKind::deleted_copy);
static_assert(copy_kind_v<int*> == CopyKind::borrow && copy_kind_v<void (*)()> == CopyKind::borrow);
static_assert(copy_kind_v<int Plain::*> == CopyKind::borrow && copy_kind_v<HoldsAddress> == CopyKind::borrow);
static_assert(copy_kind_v<OwnerWord> == CopyKind::borrow, "a byte copy of the word of an owner is a second owner");
static_assert(copy_kind_v<Key> == CopyKind::secret);
static_assert(copy_kind_v<Record<Key, int>> == CopyKind::secret, "the secret is the first reason");
static_assert(copy_kind_v<WithGap> == CopyKind::padded && copy_kind_v<WithTail> == CopyKind::padded);
static_assert(copy_kind_v<ShortWord> == CopyKind::padded && copy_kind_v<Empty> == CopyKind::padded);

// A long double of x86_64 holds padding bytes.
static_assert(copy_kind_v<long double> != CopyKind::byte_copy || sizeof(long double) == 8);

// Each bit of these numbers is a value bit: a short float with a name of its
// own, a vector of floats, and a complex number.  The class std::complex holds
// one complex number, as Wave does.
struct ShortFloat {
    _Float16 value = 0;
};
struct RealLanes {
    float __attribute__((vector_size(16))) lanes{};
};
template <class Number>
struct Wave {
    Number number{};
};
__extension__ using NarrowWave = Wave<_Complex float>;
__extension__ using WideWave = Wave<_Complex long double>;
static_assert(copy_kind_v<ShortFloat> == CopyKind::byte_copy && copy_kind_v<RealLanes> == CopyKind::byte_copy);
static_assert(copy_kind_v<NarrowWave> == CopyKind::byte_copy);
static_assert(copy_kind_v<WideWave> == copy_kind_v<long double>, "each part of a wide number has padding bits");

// ── The kind of an owner is the kind of its element ────────────────────

template <class T>
using ListOf = FixedList<T, 4>;
template <class T>
using ArrayOf = FixedArray<T, 4>;
template <class T>
using ListOfLists = FixedList<FixedList<T, 4>, 2>;
template <class T>
using OneOfWord = OneOf<T, std::uint64_t>;

// True when the owner of an element has the kind of the element, for a padded,
// a borrowed, a secret and an owning element.  An owner that is not trivially
// copyable gives not_byte_copy.
template <template <class> class Owner>
inline constexpr bool reads_its_element =
    copy_kind_v<Owner<WithGap>> == CopyKind::padded && copy_kind_v<Owner<HoldsAddress>> == CopyKind::borrow
    && copy_kind_v<Owner<Key>> == CopyKind::secret && copy_kind_v<Owner<OwnerWord>> == CopyKind::borrow
    && copy_kind_v<Owner<Box<int>>> == CopyKind::not_byte_copy;
static_assert(reads_its_element<ListOf> && copy_kind_v<ListOf<Plain>> == CopyKind::byte_copy);
static_assert(reads_its_element<ArrayOf> && copy_kind_v<ArrayOf<Plain>> == CopyKind::byte_copy);
static_assert(reads_its_element<ListOfLists>);
static_assert(reads_its_element<OneOfWord> && copy_kind_v<OneOfWord<Plain>> == CopyKind::byte_copy);
static_assert(reads_its_element<Option>);
static_assert(copy_kind_v<ListOf<Empty>> == CopyKind::padded && copy_kind_v<ArrayOf<Empty>> == CopyKind::padded);

// A sum of at most 16 bytes writes zeros after a shorter alternative, so each
// byte has a name.  A larger sum writes none there, and the bytes keep what an
// earlier value left.  A sum whose alternatives fill it has no such byte.
using TwoWords = Record<std::uint64_t, std::uint64_t>;
static_assert(copy_kind_v<Option<std::uint64_t>> == CopyKind::byte_copy);
static_assert(copy_kind_v<OneOf<std::uint64_t, std::uint32_t>> == CopyKind::byte_copy);
static_assert(copy_kind_v<Option<TwoWords>> == CopyKind::padded);
static_assert(copy_kind_v<OneOf<TwoWords, std::uint64_t>> == CopyKind::padded);
static_assert(copy_kind_v<OneOf<TwoWords, WithNamedPad>> == CopyKind::byte_copy);
// While the empty member of a union lives, its byte has no name.
union[[= closed_tag{}]] EmptyOrByte {
    Empty nothing;
    std::uint8_t byte;
};
static_assert(copy_kind_v<EmptyOrByte> == CopyKind::padded);

// An owner that keeps its value in an array of bytes, with no member of its
// type, holds the secret of the value.
class SlotOwner final {};
class SlotRole final {};
static_assert(HoldsSecret<HandoffSlot<Key, SlotOwner, SlotRole>> && HoldsSecret<Immortal<Key>>);
static_assert(!HoldsSecret<HandoffSlot<Plain, SlotOwner, SlotRole>> && !HoldsSecret<Immortal<Plain>>);
static_assert(copy_kind_v<HandoffSlot<Key, SlotOwner, SlotRole>> == CopyKind::secret);

// A text moves by its own code, because its seal refuses a copy of its bytes.
static_assert(copy_kind_v<FixedText<16>> == CopyKind::not_byte_copy);
static_assert(copy_kind_v<TextView> == CopyKind::not_byte_copy);

// ── The concepts of the doors ──────────────────────────────────────────

static_assert(CopyElement<Plain> && FillElement<Plain> && !CopyElement<WithGap> && !FillElement<HoldsAddress>);
static_assert(ByteCopyElement<Plain> && ByteCopyElement<HoldsAddress> && ByteCopyElement<OwnerWord>);
static_assert(!ByteCopyElement<WithGap> && !ByteCopyElement<Key> && !ByteCopyElement<NoCopy>);
static_assert(SignalElement<Empty> && !SignalElement<Plain> && !SignalElement<WithGap> && !ByteCopyElement<Empty>);

// The tag of a sum, at each depth of a value.
struct HoldsChoice {
    std::uint64_t word = 0;
    FixedArray<Option<std::uint64_t>, 2> choices{};
};
struct BasedOnChoice : HoldsChoice {};
static_assert(holds_sum_tag_v<Option<std::uint64_t>> && holds_sum_tag_v<OneOf<std::uint64_t, std::uint32_t>>);
static_assert(holds_sum_tag_v<Result<std::uint64_t, CopyKind>>);
static_assert(holds_sum_tag_v<HoldsChoice> && holds_sum_tag_v<HoldsChoice[3]> && holds_sum_tag_v<BasedOnChoice>);
static_assert(!holds_sum_tag_v<Plain> && !holds_sum_tag_v<std::uint64_t> && !holds_sum_tag_v<Empty>);
static_assert(!holds_sum_tag_v<Option<std::uint64_t>*> && !holds_sum_tag_v<HoldsAddress>);

// The compare of the bytes gives the answer of equal.  A class whose own ==
// reads one of its two members is no such element, although it has no padding.
struct ComparesKey {
    std::uint32_t key = 0;
    std::uint32_t note = 0;
    constexpr bool operator==(ComparesKey const& other) const noexcept { return key == other.key; }
};
struct ComparesEach {
    std::uint32_t key = 0;
    std::uint32_t note = 0;
    bool operator==(ComparesEach const&) const noexcept = default;
};
static_assert(equal(ComparesKey{.key = 1, .note = 2}, ComparesKey{.key = 1, .note = 3}));
static_assert(CopyElement<ComparesKey> && !CompareElement<ComparesKey> && CompareElement<ComparesEach>);
static_assert(CompareElement<int> && CompareElement<bool> && CompareElement<CopyKind>);
static_assert(CompareElement<float> && CompareElement<double> && CompareElement<Id<IdTag, std::uint32_t>>);
static_assert(EqualsByBytes<int*> && !CompareElement<int*>);
static_assert(!CompareElement<WithGap> && !CompareElement<ListOf<Plain>> && !CompareElement<Plain>);

}  // namespace foundation::core::detail::copy_element_checks
