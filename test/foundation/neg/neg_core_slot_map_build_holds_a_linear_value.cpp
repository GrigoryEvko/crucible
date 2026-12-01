// A build of insert_with_key that holds a linear value by value does not
// compile: the door does not call the build when no slot is free, so the
// linear capture would end with no consume.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/core/SlotMap.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

struct HandleTag final {};

// A linear value.  The seal makes its assignment user-provided, so it is not
// trivially copyable.
struct[[= ::foundation::linear::linear{}]] Token final {
    int id = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    explicit Token(int from) noexcept : id{from} {}
    Token(Token&& other) noexcept : id{other.id} {}
    Token& operator=(Token&& other) noexcept {
        id = other.id;
        return *this;
    }
    Token(Token const&) = delete;
};

int main() {
    auto map = ::foundation::core::mint_slot_map<int, HandleTag>(
        ::foundation::effects::testing::test().alloc,
        ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>{4});
    static_cast<void>(map.insert_with_key([held = Token{1}](auto const /*key*/) noexcept { return held.id; }));
    return static_cast<int>(map.size());
}
