// find_lower_bound of foundation/core/Sort.h takes only a total order of
// floats.  A View sorted by Ascending holds each NaN at its place, and < finds
// no place for a NaN, so the deleted twin refuses the less function < .

#include <foundation/core/Array.h>
#include <foundation/core/Sort.h>

int main() {
    ::foundation::core::FixedArray<float, 3> const sorted{1.0f, 2.0f, 3.0f};
    auto const less = [](float const& left, float const& right) noexcept { return left < right; };
    return static_cast<int>(::foundation::core::find_lower_bound(sorted.view(), 2.0f, less));
}
