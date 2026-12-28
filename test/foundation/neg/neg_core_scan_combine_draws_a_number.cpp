// Negative compile test.  This file must fail to compile.
//
// The combine draws the next number of its own stream for each call.  A scan states no
// sequence of its calls, so the number of a pair is not stated either.  The call of the
// combine is not const, so the scan refuses it (WritingTreeCombine of
// foundation/core/Reduce.h).

#include <foundation/core/Array.h>
#include <foundation/core/Scan.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {
struct DrawingAdd {
    std::uint64_t drawn = 1;
    constexpr std::uint64_t operator()(std::uint64_t const& left, std::uint64_t const& right) noexcept {
        drawn = drawn * 5 + 1;
        return left + right + (drawn >> 63U);
    }
};
}  // namespace

int main() {
    namespace core = ::foundation::core;
    core::FixedArray<std::uint64_t, 4> const values{1, 2, 3, 4};
    auto sums = core::mint_heap_array(::foundation::effects::testing::test().alloc,
                                      core::HeapCount<std::uint64_t>::constant<4>(), std::uint64_t{0});
    sums = core::with_mut(std::move(sums), [&values](auto out) noexcept {
        core::scan_inclusive(core::View<std::uint64_t const>{values.view()}, std::move(out), DrawingAdd{});
    });
    static_cast<void>(sums);
    return 0;
}
