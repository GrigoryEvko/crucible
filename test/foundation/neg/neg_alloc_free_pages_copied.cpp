// The runs of free pages hold only in the frame of the step that found them.  A copy
// could outlive that frame, and a take could then give a block of a run out before
// the decommit.  So the list of the runs does not copy.

#include <foundation/alloc/FreePages.h>

#include <cstddef>

[[nodiscard]] std::size_t count_of_a_copy(::foundation::alloc::FreePages const& pages) noexcept;

[[nodiscard]] std::size_t count_of_a_copy(::foundation::alloc::FreePages const& pages) noexcept {
    ::foundation::alloc::FreePages const kept = pages;
    return kept.runs().size();
}

int main() { return 0; }
