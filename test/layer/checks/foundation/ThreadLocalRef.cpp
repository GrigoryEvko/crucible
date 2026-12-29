// The compile-time checks of foundation/ThreadLocalRef.h.

#include <foundation/ThreadLocalRef.h>

#include <foundation/Quarantine.h>

namespace foundation {

namespace detail::thread_local_ref_self_test {

struct CounterTag {};
struct AccumulatorTag {};
struct OtherTag {};

using IntCounter = ThreadLocalRef<CounterTag, int>;
using IntAccumulator = ThreadLocalRef<AccumulatorTag, int>;
using DoubleOther = ThreadLocalRef<OtherTag, double>;

// The handle is an empty tag: it holds nothing, so it costs one byte and
// collapses to none as a member under [[no_unique_address]].
static_assert(sizeof(IntCounter) == 1 && sizeof(DoubleOther) == 1);
static_assert(std::is_empty_v<IntCounter> && std::is_trivially_copyable_v<IntCounter>);

inline constexpr IntCounter c_default{};
inline constexpr IntCounter c_copy = c_default;

static_assert(std::is_same_v<IntCounter::tag_type, CounterTag>);
static_assert(std::is_same_v<IntCounter::value_type, int>);
static_assert(std::is_same_v<DoubleOther::tag_type, OtherTag>);
static_assert(std::is_same_v<DoubleOther::value_type, double>);

static_assert(!std::is_same_v<IntCounter, IntAccumulator>);
static_assert(!std::is_same_v<IntCounter, DoubleOther>);

static_assert(std::is_copy_constructible_v<IntCounter> && std::is_copy_assignable_v<IntCounter>);
static_assert(std::is_move_constructible_v<IntCounter> && std::is_move_assignable_v<IntCounter>);

static_assert(IntCounter::value_type_name() == "int");
static_assert(DoubleOther::value_type_name() == "double");

// A value fits a cell of thread_local_cell_bytes bytes, it is trivially copyable
// and trivially destructible, and T{} is zero bytes.
template <typename T>
concept NamesACell = requires { typename ThreadLocalRef<CounterTag, T>; };
struct EightBytes {
    unsigned int low = 0;
    unsigned int high = 0;
};
struct SixteenBytes {
    unsigned long long low = 0;
    unsigned long long high = 0;
};
struct CountsCopies {
    int value = 0;
    CountsCopies() = default;
    CountsCopies(CountsCopies const& other) noexcept : value{other.value + 1} {}
};
static_assert(NamesACell<int> && NamesACell<double> && NamesACell<unsigned long long> && NamesACell<EightBytes>);
static_assert(!NamesACell<SixteenBytes>);
static_assert(!NamesACell<CountsCopies>);

// An enumeration, a bool and a floating-point value are zero bytes at T{}.
enum class Shade : unsigned char {
    dark,
    light
};
struct Scalars {
    Shade shade{};
    bool is_set = false;
    unsigned short count = 0;
    float weight = 0.0F;
};
static_assert(NamesACell<Scalars> && NamesACell<Shade> && NamesACell<bool> && NamesACell<float>);

// A cell starts as zero bytes, so a type with a different first value has no
// cell.  A type with a padding byte has none either, because the byte has no
// value in T{}.
struct StartsAtOne {
    unsigned int count = 1;
};
struct HasPadding {
    unsigned int count = 0;
    unsigned char kind = 0;
};
static_assert(!NamesACell<StartsAtOne> && !NamesACell<HasPadding>);
static_assert(sizeof(detail::ThreadLocalTable) == thread_local_cell_count * thread_local_cell_bytes);

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[walk-value-cell]: the walk of a value of a cell reads raw pointers and pointers to members")

// A cell starts as zero bytes, so a value whose T{} is not zero bytes has no
// cell: a pointer to a member at each depth of the value.  A null pointer to a
// data member is all ones on the Itanium ABI.
struct Holder {
    int field = 0;
};
struct HoldsMemberPointer {
    int Holder::* member = nullptr;
};
struct BaseHoldsMemberPointer : HoldsMemberPointer {};
struct NestsMemberPointer {
    HoldsMemberPointer inner{};
};
struct NestsMemberPointerArray {
    int Holder::* members[1]{};
};
static_assert(!NamesACell<int Holder::*>);
static_assert(!NamesACell<HoldsMemberPointer>);
static_assert(!NamesACell<BaseHoldsMemberPointer>);
static_assert(!NamesACell<NestsMemberPointer>);
static_assert(!NamesACell<NestsMemberPointerArray>);
static_assert(!NamesACell<HoldsMemberPointer const>);

// A cell of a thread lives longer than each borrow, so a raw pointer has no
// cell, alone and in a member.  A pointer to code has none either.
struct HoldsPointer {
    Holder const* holder = nullptr;
};
static_assert(!NamesACell<HoldsPointer> && !NamesACell<Holder const*> && !NamesACell<void (*)()>);

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace detail::thread_local_ref_self_test

}  // namespace foundation
