// A SharedLocked of a holder of a linear token.  A linear value in a lock
// leaves no owner that must consume it, so the constraint HoldsNoLinearValue
// on the template head of the lock refuses the name of such a lock.

#include <fixy/os/SharedLocked.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>

namespace {

struct[[= ::foundation::linear::linear{}]] LinearToken final {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    LinearToken() noexcept = default;
    LinearToken(LinearToken&&) noexcept = default;
    LinearToken& operator=(LinearToken&&) noexcept { return *this; }
    LinearToken(LinearToken const&) = delete("a linear token has one owner");
};

struct Holder {
    LinearToken token{};
};

struct LockTag {};
struct LockBrand {};

}  // namespace

int main() { return static_cast<int>(sizeof(::fixy::SharedLocked<Holder, LockTag, LockBrand>)); }
