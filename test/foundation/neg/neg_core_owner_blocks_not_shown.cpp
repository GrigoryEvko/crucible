// An owner state that names facts and shows no block would keep its storage for
// ever, so OwnerBlocks takes no such state.

#include <foundation/core/Storage.h>

#include <cstdint>

namespace neg_storage {

struct ShowsNoBlock final {
    using facts = ::foundation::core::detail::BoundedCount<std::uint64_t>;
    ::foundation::core::detail::HeldBlock<facts> block{};
};

}  // namespace neg_storage

int main() {
    ::foundation::core::detail::OwnerBlocks::release(neg_storage::ShowsNoBlock{});
    return 0;
}
