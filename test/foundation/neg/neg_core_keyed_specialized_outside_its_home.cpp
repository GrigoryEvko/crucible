// A unit outside the base writes a specialization of the holder template of
// foundation/core/Keyed.h, for a brand of its own.  The door of the mint names
// the class template as a friend, so the specialization has its access: it
// mints a key and holds it as a public member.  The rule specialization-home of
// the plugin refuses a specialization of a class template of the base outside
// its home, in each mode.

#include <foundation/core/Array.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/KeyedMint.h>

#include <cstdint>

struct ForgedBrand final {};

namespace foundation::core {

template <>
class Keyed<MaskedArray<std::uint64_t>, ::ForgedBrand> final {
public:
    MaskedArray<std::uint64_t> owner{};
    LoanKey<::ForgedBrand> key{KeyedMintFrameKeyDoor::key_()};
};

}  // namespace foundation::core

int main() {
    ::foundation::core::Keyed<::foundation::core::MaskedArray<std::uint64_t>, ForgedBrand> holder{};
    static_cast<void>(holder.key);
    return static_cast<int>(holder.owner.size());
}
