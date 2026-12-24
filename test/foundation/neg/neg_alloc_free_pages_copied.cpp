// A run of free pages holds only in the frame of the step that found it.  A copy
// could outlive that frame, and a take could then give a block of the run out before
// the decommit.  So the run does not copy.

#include <foundation/alloc/FreePages.h>

#include <cstdint>

[[nodiscard]] std::uint32_t count_of_a_copy(::foundation::alloc::FreePages const& pages) noexcept;

[[nodiscard]] std::uint32_t count_of_a_copy(::foundation::alloc::FreePages const& pages) noexcept {
    ::foundation::alloc::FreePages const kept = pages;
    return kept.count();
}

int main() { return 0; }
