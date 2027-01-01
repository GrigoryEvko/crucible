#pragma once

// A shortage of memory for some pages of a test.
//
//   settle_new_pages()                 the kernel puts each page of the host into its lists, so the next offer from any
//                                      CPU finds the page.  The call waits for each CPU of the host, which takes long on
//                                      a busy one, so no loop makes it
//   press_on_pages(first, bytes)       the kernel takes the offered pages of the range that stand in its lists (the
//                                      offers of foundation/os/PageSource.h).  Each other page keeps its bytes: it stays,
//                                      or it goes to the swap
//   take_offered_pages(first, bytes)   both calls
//
// The kernel holds the last pages that a CPU took in a small batch of that CPU, and an offer from another CPU passes over
// them.  An offered page waits in such a batch too.  A bind that moves pages empties the batches of each CPU first.
// MADV_PAGEOUT asks the kernel to take the pages of the range now, so no test has to fill the memory of the host.

#include <fixy/Core.h>
#include <foundation/Quarantine.h>

#include <cstdint>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[makes-a-shortage]: the test asks the kernel to take the offered pages of a range now")
#include <linux/mempolicy.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace crucible::test {

// The page of the bind, at the start of a page of each size that a host has.  Nothing touches it, so it has no frame.
alignas(65536) inline constinit unsigned char bound_page[65536]{};

// The call makes and ends no map, because the runtime of a sanitizer answers those with calls of madvise.
inline void settle_new_pages() noexcept {
    CRUCIBLE_FATAL_INVARIANT(
        ::syscall(SYS_mbind, bound_page, sizeof bound_page, MPOL_DEFAULT, nullptr, 0UL, MPOL_MF_MOVE) == 0);
}

inline void press_on_pages(std::uint64_t first, std::uint64_t bytes) noexcept {
    CRUCIBLE_FATAL_INVARIANT(::syscall(SYS_madvise, first, bytes, MADV_PAGEOUT) == 0);
}

inline void take_offered_pages(std::uint64_t first, std::uint64_t bytes) noexcept {
    settle_new_pages();
    press_on_pages(first, bytes);
}

}  // namespace crucible::test
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
