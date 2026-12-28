// The body of a scope over a ViewMut captures a linear end by move.  The scope
// mint calls the body, and a call is no consume, so the end would end with the
// body.  The mint refuses a body that holds a linear value.

#include <foundation/Linear.h>
#include <foundation/core/Branded.h>
#include <foundation/core/Keyed.h>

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
    auto storage = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>,
                                                  ::foundation::core::FixedArray<int, 4>{1, 2, 3, 4});
    return storage.with_mut([](auto run) noexcept -> int {
        End end{1};
        return ::foundation::core::mint_branded_scope(std::move(run), [held = std::move(end)](auto& writer) noexcept {
            return static_cast<int>(writer.size()) + held.handle;
        });
    });
}
