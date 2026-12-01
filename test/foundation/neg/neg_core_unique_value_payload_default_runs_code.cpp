// A payload of a UniqueValue whose default constructor calls code of the
// caller.  A move of a UniqueValue starts the empty value in its source, and
// MoveRunsCode reads no default constructor, so a door that trusts it would run
// that code with no guard.  The empty value must be a constant, so the payload
// is refused.

#include <foundation/core/UniqueValue.h>

#include <cstdint>

void count_a_start() noexcept;

namespace {

struct StartsWithCode {
    std::uint64_t word = 0;
    StartsWithCode() noexcept { count_a_start(); }
    StartsWithCode(StartsWithCode const&) noexcept = default;
};

}  // namespace

int main() {
    [[maybe_unused]] ::foundation::core::UniqueValue<StartsWithCode> const held{};
    return 0;
}
