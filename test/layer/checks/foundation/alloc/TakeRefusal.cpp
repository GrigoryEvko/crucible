// The compile-time checks of foundation/alloc/TakeRefusal.h.

#include <foundation/alloc/TakeRefusal.h>

#include <type_traits>

namespace foundation::alloc {

namespace take_refusal_check {

[[nodiscard]] consteval AllocError error_of(TakePart part) noexcept {
    return alloc_error_of(TakeRefusal{part, os::Errno::enomem});
}

// Each part of the start of the root gives one error, because its remedy is
// the same: more room for the process.
static_assert(error_of(TakePart::fork_handlers) == AllocError::root_refused);
static_assert(error_of(TakePart::window) == AllocError::root_refused);
static_assert(error_of(TakePart::heap_table) == AllocError::root_refused);
static_assert(error_of(TakePart::span_registry) == AllocError::root_refused);
static_assert(error_of(TakePart::envelope_table) == AllocError::root_refused);
static_assert(error_of(TakePart::fork_canary) == AllocError::root_refused);

// Each part with a fixed size gives an error of its own.
static_assert(error_of(TakePart::heap_table_full) == AllocError::heap_table_full);
static_assert(error_of(TakePart::window_full) == AllocError::window_full);
static_assert(error_of(TakePart::span_table) == AllocError::span_table_refused);

// Memory that the host refused is out of memory, whatever part asked for it.
static_assert(error_of(TakePart::thread_exit_hook) == AllocError::out_of_memory);
static_assert(error_of(TakePart::heap_memory) == AllocError::out_of_memory);
static_assert(error_of(TakePart::chunk_memory) == AllocError::out_of_memory);
static_assert(error_of(TakePart::chunk_records) == AllocError::out_of_memory);
static_assert(error_of(TakePart::span_memory) == AllocError::out_of_memory);

// A refusal is an error of a Result: a small class with a trivial copy.
static_assert(std::is_trivially_copyable_v<TakeRefusal> && sizeof(TakeRefusal) <= 8);
static_assert(core::ErrorValue<TakeRefusal>);

}  // namespace take_refusal_check

}  // namespace foundation::alloc
