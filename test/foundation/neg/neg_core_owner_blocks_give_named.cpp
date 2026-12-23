// The give of a block is private to OwnerBlocks.  Code that named the facts, the
// address and the count of a give itself could name another size class than the
// take did, and no message would tell.

#include <foundation/core/Storage.h>

#include <cstddef>
#include <cstdint>

int main() {
    using Facts = ::foundation::core::detail::BoundedCount<std::uint64_t>;
    std::uint64_t word = 0;
    ::foundation::core::detail::HeldBlock<Facts> const block{&word, ::foundation::core::ElementCount{std::size_t{1}}};
    ::foundation::core::detail::OwnerBlocks::give_<Facts>(block);
    return 0;
}
