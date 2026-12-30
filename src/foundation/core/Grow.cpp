// The cold bodies of the growable owners of the Region family
// (foundation/core/Grow.h): the arithmetic of the next capacity, and the two
// growths of a GrowText.

#include <foundation/core/Grow.h>

#include <foundation/core/Storage.h>

#include <cstddef>
#include <utility>

namespace foundation::core {

namespace detail {

namespace {

// The bytes of the first storage of a growable owner: one cache line.
constexpr std::size_t kFirstStorageBytes = 64;

}  // namespace

namespace owner {

namespace {

// Moves the characters of the text into target, new storage of next
// characters, puts the count characters at characters after them, and gives
// the old storage back.  The characters can lie in the old storage, so the
// copy comes before the give.  The two growths of a GrowText share it.
// Complexity: O(size + count) copies.
[[gnu::always_inline]] inline void move_into_storage_(GrowTextState& state, char* target, std::size_t next,
                                                      char const* characters, std::size_t count) noexcept {
    std::size_t const needed = state.size + count;
    if (state.size != 0) {
        __builtin_memcpy(target, state.first, state.size);
    }
    __builtin_memcpy(target + state.size, characters, count);
    OwnerBlocks::give_blocks(state);
    state.first = target;
    state.size = needed;
    state.capacity = next;
    poison_slots_(target + needed, next - needed);
}

}  // namespace

}  // namespace owner

std::size_t next_capacity_(std::size_t capacity, std::size_t needed, std::size_t maximum,
                           std::size_t element_bytes) noexcept {
    std::size_t next = 0;
    if (capacity == 0) {
        next = element_bytes < kFirstStorageBytes ? kFirstStorageBytes / element_bytes : 1;
    } else {
        next = capacity <= maximum / 2 ? capacity * 2 : maximum;
    }
    if (next < needed) next = needed;
    if (next > maximum) return maximum;
    // The slot of the class of the storage can hold more elements than next.  The
    // elements that fill it have the same class, so the give finds the same bin.
    for (::foundation::alloc::SizeClass const size_class :
         ::foundation::alloc::class_of_rounded_bytes(ByteCount{next * element_bytes})) {
        next = ::foundation::alloc::slot_bytes(size_class).raw() / element_bytes;
    }
    return next < maximum ? next : maximum;
}

namespace owner {

void grow_text_(GrowTextState& state, PlaceRight<Alloc> right, char const* characters, std::size_t count) noexcept {
    using Facts = GrowTextState::facts;
    std::size_t const next = next_capacity_(state.capacity, state.size + count, state.maximum, 1);
    char* const target =
        take_storage_<Facts>(right, Facts::count::check(next).expect("the next storage of a GrowText is a layout"));
    move_into_storage_(state, target, next, characters, count);
}

// The next capacity is at most the maximum of the text, and above the
// capacity, so it is above zero.  A capacity past kMaxBlockBytes is no count of
// a layout, so the growth gives layout_too_large for it, and the door then
// judges only the memory of the host.
Result<Unit, GrowRefusal> try_grow_text_(GrowTextState& state, PlaceRight<Alloc> right, char const* characters,
                                         std::size_t count) noexcept {
    using Facts = GrowTextState::facts;
    std::size_t const next = next_capacity_(state.capacity, state.size + count, state.maximum, 1);
    Option<Facts::count> slots = Facts::count::check(next);
    if (slots.is_none()) [[unlikely]] {
        return err(GrowRefusal::layout_too_large);
    }
    StorageTake<Facts> taken = try_take_storage_<Facts>(right, std::move(slots).expect("the test above found a count"));
    if (taken.is_err()) [[unlikely]] {
        return err(grow_refusal_of(taken.err().value_or(::foundation::alloc::AllocError::out_of_memory)));
    }
    char* const target = std::move(taken).expect("a take with no error holds storage");
    move_into_storage_(state, target, next, characters, count);
    return Unit{};
}

}  // namespace owner

}  // namespace detail

}  // namespace foundation::core
