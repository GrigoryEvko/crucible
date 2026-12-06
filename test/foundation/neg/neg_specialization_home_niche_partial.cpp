// A partial specialization of the niche reader for each pointer type, in a
// file outside the base, gives an empty value to types that no class states.
// A class states its niche only with the members of its own definition, and
// only foundation/core/Choice.h specializes niche, so the rule
// specialization-home refuses the specialization.

#include <foundation/core/Choice.h>

template <class T>
struct foundation::core::niche<T*> {
    [[nodiscard]] static constexpr T* empty(niche_key<T*> const&) noexcept { return nullptr; }
    [[nodiscard]] static constexpr bool is_empty(niche_key<T*> const&, T* const& value) noexcept {
        return value == nullptr;
    }
};

int main() { return 0; }
