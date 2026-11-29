// A maker holds a linear token as an empty member, so the maker is empty.
// mint_keyed calls the maker with no consume, and the token would end with no
// door.  The deleted twin of the mint refuses each maker that holds a linear
// value.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/KeyedMint.h>

namespace core = ::foundation::core;

struct[[= ::foundation::linear::linear{}]] Token final {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    Token() noexcept = default;
    Token(Token&&) noexcept = default;
    Token& operator=(Token&&) noexcept { return *this; }
    Token(Token const&) = delete;
};

struct TokenArrayOwner final {
    [[no_unique_address]] Token token{};

    [[nodiscard]] constexpr core::FixedArray<int, 4>
    operator()(core::MintedBrand<core::Unkeyed> /*proof*/) const noexcept {
        return core::FixedArray<int, 4>{};
    }
};

int main() {
    auto holder = core::mint_keyed(TokenArrayOwner{});
    return holder.read(core::index<0>());
}
