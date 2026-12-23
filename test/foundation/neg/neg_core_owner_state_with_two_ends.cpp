// An owner state that names the facts of its storage writes no release of its own.
// The core gives its blocks back, and a second release could give one back with
// other facts, so the core takes no state with the two.

#include <foundation/core/Owner.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Storage.h>

#include <cstddef>
#include <cstdint>

namespace neg_storage {

struct TwoEnds final {
    using owner_state_mark = ::foundation::core::OwnerStateMark;
    using facts = ::foundation::core::detail::BoundedCount<std::uint64_t>;
    std::uint64_t* first = nullptr;
    std::size_t count = 0;
    static constexpr TwoEnds emptied(TwoEnds const& /*state*/) noexcept { return {}; }
    static constexpr ::foundation::core::detail::HeldBlock<facts> block_of(TwoEnds const& state) noexcept {
        return {state.first, ::foundation::core::ElementCount{state.count}};
    }
    static constexpr void release(TwoEnds const& /*state*/) noexcept {}
};

}  // namespace neg_storage

int main() {
    ::foundation::core::OwnerCore<neg_storage::TwoEnds, ::foundation::core::Box<int>> const* const core = nullptr;
    return core == nullptr;
}
