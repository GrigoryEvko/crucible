// An owner state that names the facts of its storage writes no release of its own.
// The core gives its blocks back, and a second release could give one back with
// other facts, so the core takes no state with the two.

#include <foundation/core/Owner.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Storage.h>

#include <cstdint>

namespace neg_storage {

struct TwoEnds final {
    using owner_state_mark = ::foundation::core::OwnerStateMark;
    using facts = ::foundation::core::detail::BoundedCount<std::uint64_t>;
    ::foundation::core::detail::HeldBlock<facts> block{};
    static constexpr TwoEnds emptied(TwoEnds const& /*state*/) noexcept { return {}; }
    static constexpr auto block_of(TwoEnds const& state) noexcept { return state.block; }
    static constexpr void release(TwoEnds const& /*state*/) noexcept {}
};

}  // namespace neg_storage

int main() { return sizeof(::foundation::core::OwnerCore<neg_storage::TwoEnds, ::foundation::core::Box<int>>) == 0; }
