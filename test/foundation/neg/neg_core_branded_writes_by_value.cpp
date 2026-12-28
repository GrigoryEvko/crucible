// The writer of a scope is the one writer of its run, so it does not copy, and a
// body takes it by reference.

#include <foundation/core/Branded.h>
#include <foundation/core/Keyed.h>

#include <utility>

int main() {
    auto storage = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>,
                                                  ::foundation::core::FixedArray<int, 4>{1, 2, 3, 4});
    return storage.with_mut([](auto run) noexcept -> int {
        return ::foundation::core::mint_branded_scope(std::move(run), [](auto& writer) noexcept -> int {
            auto second = writer;
            return static_cast<int>(second.size());
        });
    });
}
