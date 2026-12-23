// The lowering probe of the prefetch doors of the base (foundation/core/Ref.h).
// own_first_line and own_second_line ask for a line in the state that lets a
// store change it.  Each target has one instruction for that: prefetchw on each
// level of x86-64, and prfm pstl1keep on aarch64.  GCC emits prefetcht0 for the
// builtin at each level of x86-64, which asks for a shared copy, so the check
// reads the bytes of the two functions (test/lowering/check_lowering.py).

#include <foundation/core/Ref.h>

#include <cstdint>

namespace lowering {

struct alignas(64) TwoLines {
    std::uint64_t first = 0;
    std::uint64_t others[15]{};
};

void own_first_line(TwoLines const& lines) noexcept;
void own_second_line(TwoLines const& lines) noexcept;

}  // namespace lowering

void lowering::own_first_line(TwoLines const& lines) noexcept {
    ::foundation::core::prefetch<::foundation::core::PrefetchAccess::write, 3>(lines);
}

void lowering::own_second_line(TwoLines const& lines) noexcept {
    ::foundation::core::prefetch_byte<::foundation::core::PrefetchAccess::write, 3, 64>(lines);
}
