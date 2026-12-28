// The compile-time checks of foundation/SwissTableBuffer.h.

#include <foundation/SwissTableBuffer.h>
#include <foundation/core/Array.h>

namespace foundation {

namespace detail::swiss_table_buffer_self_test {

// A class that holds a proof, whose lifetime cannot start over bytes.
using ::foundation::lifetime::detail::HoldsProof;

static_assert(!std::is_copy_constructible_v<SwissTableBuffer<void*>>);
static_assert(!std::is_copy_assignable_v<SwissTableBuffer<void*>>);
static_assert(std::is_nothrow_move_constructible_v<SwissTableBuffer<void*>>);
static_assert(std::is_nothrow_move_assignable_v<SwissTableBuffer<void*>>);
static_assert(SwissTableSlot<const int*> && SwissTableSlot<std::uint64_t>);
static_assert(!SwissTableSlot<HoldsProof>, "a slot type whose subobject cannot start its lifetime is refused");
static_assert(!SwissTableSlot<int&>, "no lifetime start binds a reference slot");

// A new buffer lends slots of zero bytes, so zero bytes are a value of the slot.
enum class NamesZero : std::uint8_t {
    empty,
    full
};
enum class StartsAtOne : std::uint8_t {
    first = 1,
    second = 2
};
struct NamedSlot {
    bool is_last = false;
    NamesZero state = NamesZero::empty;
};
struct FullSlot {
    bool is_last = false;
    NamesZero state = NamesZero::full;
};
struct KindSlot {
    std::uint8_t row = 0;
    StartsAtOne kind{};
};
static_assert(SwissTableSlot<bool> && SwissTableSlot<NamesZero> && SwissTableSlot<NamedSlot>);
static_assert(!SwissTableSlot<StartsAtOne> && !SwissTableSlot<FullSlot> && !SwissTableSlot<KindSlot>);
// The null value of a pointer to a data member has other bytes than zero.
using MemberOfASlot = decltype(&NamedSlot::is_last);
static_assert(!SwissTableSlot<MemberOfASlot> && !SwissTableSlot<core::FixedArray<MemberOfASlot, 1>>);
static_assert(SwissTableSlot<core::FixedArray<NamedSlot, 1>>);
static_assert(is_swiss_table_capacity(0) && is_swiss_table_capacity(16) && is_swiss_table_capacity(1024));
static_assert(!is_swiss_table_capacity(8) && !is_swiss_table_capacity(24) && !is_swiss_table_capacity(1)
              && !is_swiss_table_capacity(swiss_table_max_capacity * 2));

// A buffer is two pointers and its capacity.  The facts give the bytes of its allocation.
static_assert(sizeof(SwissTableBuffer<void*>) == 3 * sizeof(std::size_t));

// The take of an allocation asks for the token of its place.
template <class Buffer, class... Arguments>
concept Allocates = requires(Arguments const&... arguments) { Buffer::allocate(arguments...); };
static_assert(Allocates<SwissTableBuffer<void*>, core::Alloc, std::size_t>);
static_assert(!Allocates<SwissTableBuffer<void*>, std::size_t>
              && !Allocates<SwissTableBuffer<void*>, int, std::size_t>);

// The layout of a table: 16 control bytes and 16 slots of 8 bytes round up to 192 bytes.
// The slots start at the capacity for each slot type and each capacity, because a
// capacity is a multiple of the widest alignment of a slot.
template <class Slot>
using StorageOf = typename core::detail::owner::SwissTableBufferState<Slot, core::Alloc>::facts;
template <class Slot>
inline constexpr bool starts_slots_at_the_capacity = [] consteval {
    for (std::size_t capacity = swiss_table_group_width; capacity <= swiss_table_max_capacity; capacity *= 2) {
        if (StorageOf<Slot>::template offset_of<1>(core::ElementCount{capacity}) != capacity) return false;
    }
    return true;
}();
struct alignas(swiss_table_group_width) WidestSlot final {
    core::FixedArray<unsigned char, swiss_table_group_width> bytes{};
};
static_assert(StorageOf<void*>::alignment == 64 && StorageOf<void*>::bytes_of(core::ElementCount{16}).raw() == 192);
static_assert(starts_slots_at_the_capacity<void*> && starts_slots_at_the_capacity<unsigned char>
              && starts_slots_at_the_capacity<WidestSlot>);

}  // namespace detail::swiss_table_buffer_self_test

}  // namespace foundation
