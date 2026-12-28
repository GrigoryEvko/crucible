// An index of a scope over a ViewMut proves nothing after the scope, so the
// mint refuses a body that gives one as its result.

#include <foundation/core/Branded.h>
#include <foundation/core/Keyed.h>

#include <utility>

int main() {
    auto storage = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>,
                                                  ::foundation::core::FixedArray<int, 4>{1, 2, 3, 4});
    return storage.with_mut([](auto run) noexcept -> int {
        auto const escaped = ::foundation::core::mint_branded_scope(
            std::move(run), [](auto& writer) noexcept { return writer.view().index(0); });
        return escaped.is_some() ? 1 : 0;
    });
}
