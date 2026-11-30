// A keyed holder of an array of linear tokens.  The holder ends the elements of
// its owner at its own end, with no consume, so a linear element would end with
// no door.  A holder takes only an element that a holder can drop.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

namespace core = ::foundation::core;

namespace {

struct[[= ::foundation::linear::linear{}]] Token final {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    Token() noexcept = default;
    Token(Token&&) noexcept = default;
    Token& operator=(Token&&) noexcept { return *this; }
    Token(Token const&) = delete("a token is linear: a copy would be a second token");
};

struct TokensBrand final {};

}  // namespace

int main() {
    core::Keyed<core::FixedArray<Token, 2>, TokensBrand> const holder{};
    return static_cast<int>(holder.size());
}
