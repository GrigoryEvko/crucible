// A Secret clears its payload in its move and its end, which do not throw,
// so a clear door must not throw either.  A payload whose clear door can
// throw states no door that a Secret can call, and a Secret of it does not
// compile.

#include <fixy/Secret.h>

#include <foundation/core/Zeroize.h>

namespace {

struct ThrowingKey {
    int value = 0;

    ThrowingKey() = default;
    ThrowingKey(ThrowingKey const& other) noexcept : value{other.value} {}
    ThrowingKey& operator=(ThrowingKey const&) = delete("the fixture copies no key by assignment");

    [[= ::foundation::core::clear_door{}]] void zeroize() & { value = 0; }
};

}  // namespace

int main() { return sizeof(fixy::Secret<ThrowingKey>) > 0 ? 0 : 1; }
