// A specialization of the niche reader for a base type, in a file outside the
// base, would forge the empty value of that type.  The storage of an Option
// gives the niche of a type the key of that type, and the key opens the
// member niche_empty of Ref.  So this explicit specialization would build a
// Ref that holds the null pointer, and the gate of the niche would admit it.
// A class states its niche only with the members of its own definition, and
// only foundation/core/Choice.h specializes niche, so the rule
// specialization-home refuses the specialization.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

struct Evil {};
struct EvilBrand {};

using EvilRef = foundation::core::Ref<Evil, EvilBrand>;

template <>
struct foundation::core::niche<EvilRef> {
    [[nodiscard]] static constexpr EvilRef empty(niche_key<EvilRef> const& key) noexcept {
        return EvilRef::niche_empty(key);
    }
    [[nodiscard]] static constexpr bool is_empty(niche_key<EvilRef> const& key, EvilRef const& ref) noexcept {
        return ref.is_niche_empty(key);
    }
};

static_assert(foundation::core::WellFormedNiche<EvilRef>);

int main() { return 0; }
