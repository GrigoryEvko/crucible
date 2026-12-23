// An owner names one of the templates of facts of foundation/core/Storage.h.  A
// class that it writes itself could name a layout that is smaller than its
// element, so the door takes no such class, although it has each member.

#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace neg_storage {

struct OwnFacts final {
    using element = std::uint64_t;
    using place = ::foundation::core::Alloc;
    static constexpr ::foundation::alloc::Layout layout = ::foundation::alloc::Layout::of_bytes<4, 4>();
    static constexpr bool holds_secret = false;
};

}  // namespace neg_storage

int main() {
    using ::foundation::core::detail::take_storage_;
    return take_storage_<neg_storage::OwnFacts>(::foundation::effects::testing::test().alloc) == nullptr;
}
