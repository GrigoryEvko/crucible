// The function of the flat_map of a walk captures a linear end by move.  The
// walk calls the function for each element and ends it with the walk, and a
// call is no consume, so the end would end with the walk.  The linear twin of
// the adapter refuses a function that holds a linear value.
#include <foundation/Linear.h>
#include <foundation/core/Array.h>

#include <utility>

namespace {
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] End {
    int handle = 0;
    constexpr explicit End(int value) noexcept : handle{value} {}
    constexpr End(End&&) noexcept = default;
    constexpr End& operator=(End&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    End(End const&) = delete("a linear end of the fixture does not copy");
    End& operator=(End const&) = delete("a linear end of the fixture does not copy");
};
}  // namespace

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    ::foundation::core::FixedArray<int, 2> const inner{5, 6};
    End end{7};
    auto const count = values.view()
                           .walk()
                           .flat_map([held = std::move(end), run = inner.view()](int const& value) noexcept {
                               static_cast<void>(value + held.handle);
                               return run.walk();
                           })
                           .count();
    return static_cast<int>(count);
}
