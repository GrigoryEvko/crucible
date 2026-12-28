// The door that gives pages of the window back takes the proof that the heap is
// claimed.  A heap alone can be the sentinel, whose window has no source, so the
// door refuses it.

#include <foundation/alloc/FreePages.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Root.h>

[[nodiscard]] bool return_with_a_heap(::foundation::alloc::HeapState const& heap,
                                      ::foundation::alloc::FreePages const& pages) noexcept;

[[nodiscard]] bool return_with_a_heap(::foundation::alloc::HeapState const& heap,
                                      ::foundation::alloc::FreePages const& pages) noexcept {
    return ::foundation::alloc::detail::return_window_pages_(heap, pages).is_empty();
}

int main() { return 0; }
