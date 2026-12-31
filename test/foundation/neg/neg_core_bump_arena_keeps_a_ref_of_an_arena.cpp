// A Ref of an arena does not fit a field that names the tag of the arena.  The arena is
// a local object, and the tag is the brand of the objects of an arena.  So to() gives an
// arena a fresh brand and not its tag (carrier_brand_t of foundation/core/Ref.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Ref.h>

#include <cstddef>

struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};

namespace {
using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;
using Arena = ::foundation::core::BumpArena<Family>;

struct Holder {
    ::foundation::core::Ref<Arena, Family> kept;
};
}  // namespace

int main() {
    Arena short_lived = ::foundation::core::mint_bump_arena<Family>(Bytes{4096});
    Holder const holder{::foundation::core::to(short_lived)};
    static_cast<void>(holder);
    return 0;
}
