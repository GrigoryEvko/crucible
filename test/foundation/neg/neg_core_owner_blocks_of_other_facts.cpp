// An owner state shows a block of its own facts.  A block of another alignment
// names other bytes, and thus another size class, so OwnerBlocks takes no state
// that shows one.

#include <foundation/core/Storage.h>

#include <cstddef>
#include <cstdint>

namespace neg_storage {

using ::foundation::core::detail::BoundedCount;
using ::foundation::core::detail::HeldBlock;

struct OtherFacts final {
    using facts = BoundedCount<std::uint64_t>;
    std::uint64_t* first = nullptr;
    std::size_t count = 0;
    static constexpr HeldBlock<BoundedCount<std::uint64_t, 64>> block_of(OtherFacts const& state) noexcept {
        return {state.first, ::foundation::core::ElementCount{state.count}};
    }
};

}  // namespace neg_storage

int main() {
    ::foundation::core::detail::OwnerBlocks::release(neg_storage::OtherFacts{});
    return 0;
}
