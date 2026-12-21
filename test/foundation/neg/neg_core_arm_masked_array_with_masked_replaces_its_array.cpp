// The read door with_masked of a MaskedArray lends a const element to its
// body.  The body captures the array by a reference that is not const and
// moves the storage out, which frees the element that the body reads.  The
// arm gate of the door refuses a body that reaches a writer of a MaskedArray
// of the type of the receiver.

#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace core = ::foundation::core;

int main() {
    core::MaskedArray<std::uint64_t> words = core::mint_masked_array<std::uint64_t>(
        ::foundation::effects::testing::test().alloc, core::MaskedCount::constant<4>());
    core::MaskedArray<std::uint64_t> const& reader = words;
    std::uint64_t const read = reader.with_masked(1, [&words](std::uint64_t const& word) noexcept {
        core::MaskedArray<std::uint64_t> const taken{std::move(words)};
        return word + taken.size();
    });
    return static_cast<int>(read);
}
