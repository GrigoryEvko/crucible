// A holder takes a brand that names a key_proof, the brand of a held key.
// mint_held_key gives a key of such a brand to each code that builds the proof.
// A holder mints its one key itself, with a brand that no other code names, so
// it refuses a brand with a key_proof.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {

class Holder;

struct HeldBrand final {
    class key_proof final {
        friend class Holder;

        constexpr key_proof() noexcept {}

    public:
        key_proof(key_proof const&) = delete("a proof of a held key stays with its holder");
        key_proof& operator=(key_proof const&) = delete("a proof of a held key stays with its holder");
    };
};

class Holder {
public:
    [[nodiscard]] std::uint64_t size() const noexcept { return table_.size(); }

private:
    core::Keyed<core::MaskedArray<std::uint64_t>, HeldBrand> table_{};
};

}  // namespace

int main() {
    Holder const holder{};
    return static_cast<int>(holder.size());
}
