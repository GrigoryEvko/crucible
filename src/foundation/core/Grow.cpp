// The cold bodies of the growable owners of the Region family
// (foundation/core/Grow.h): the arithmetic of the next capacity, and the two
// growths of a GrowText.

#include <foundation/core/Grow.h>

#include <foundation/core/Heap.h>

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
// copy comes before the release.  The two growths of a GrowText share it.
// Complexity: O(size + count) copies.
[[gnu::always_inline]] inline void move_into_storage_(GrowTextState& state, char* target, std::size_t next,
                                                      char const* characters, std::size_t count) noexcept {
    std::size_t const needed = state.size + count;
    if (state.size != 0) {
        __builtin_memcpy(target, state.first, state.size);
    }
    __builtin_memcpy(target + state.size, characters, count);
    if (state.first != nullptr) {
        unpoison_slots_(state.first, state.capacity);
        heap_release_(static_cast<void*>(state.first), slots_layout_<char>(state.capacity));
    }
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
    if (next > maximum) next = maximum;
    return next;
}

}  // namespace detail

void GrowText::grow_and_put_(char const* characters, std::size_t count) noexcept {
    std::size_t const next = detail::next_capacity_(state_.capacity, state_.size + count, state_.maximum, 1);
    char* const target = static_cast<char*>(detail::heap_allocate_(detail::slots_layout_<char>(next)));
    detail::owner::move_into_storage_(state_, target, next, characters, count);
}

// The next capacity is at most the maximum of the text, and above the
// capacity, so it is above zero.  A capacity past kMaxBlockBytes has no
// layout, so the growth gives layout_too_large for it, and the door then
// judges only the memory of the host.
Result<Unit, GrowRefusal> GrowText::try_grow_and_put_(char const* characters, std::size_t count) noexcept {
    std::size_t const next = detail::next_capacity_(state_.capacity, state_.size + count, state_.maximum, 1);
    CRUCIBLE_TRY(layout, (::foundation::alloc::Layout::of_array<char>(ElementCount{next})
                              .map_err([](::foundation::alloc::LayoutError /*error*/) noexcept {
                                  return GrowRefusal::layout_too_large;
                              })));
    detail::HeapTake taken = detail::try_heap_allocate_(layout);
    if (taken.is_err()) [[unlikely]] {
        return err(grow_refusal_of(taken.err().value_or(::foundation::alloc::AllocError::out_of_memory)));
    }
    char* const target = static_cast<char*>(std::move(taken).expect("a take with no error holds storage"));
    detail::owner::move_into_storage_(state_, target, next, characters, count);
    return Unit{};
}

}  // namespace foundation::core
